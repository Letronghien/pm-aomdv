/*
 * Functional checks of the aomdvmp module on a small, fully known topology:
 *
 *        A
 *      /   \        S and D are 800 m apart (no direct link, range about 580 m);
 *    S       D      A, B and C each reach both S and D. S must find several link-disjoint paths,
 *      \ B C /      the rules must choose as specified, and traffic must survive a relay failure.
 */
#include "ns3/aomdvmp-module.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/wifi-module.h"

#include <iostream>
#include <map>

using namespace ns3;

static int g_fail = 0;

static void
Expect(bool ok, const std::string& what)
{
    std::cout << (ok ? "  PASS  " : "  FAIL  ") << what << std::endl;
    g_fail += !ok;
}

struct Result
{
    uint32_t rx;
    size_t pathsAtS;
    std::map<uint32_t, uint32_t> relayed;
    double bestLlt;
};

static std::map<uint32_t, uint32_t> g_relay;

static void
Forward(uint32_t node, const Ipv4Header&, Ptr<const Packet>, uint32_t)
{
    g_relay[node]++;
}

/// Static ARP: address resolution is not part of the comparison, and simultaneous ARP broadcasts of
/// several repliers collide systematically in the simulator.
static void
StaticArp(NodeContainer nodes, Ipv4InterfaceContainer ifaces, NetDeviceContainer devices)
{
    for (uint32_t i = 0; i < nodes.GetN(); ++i)
    {
        Ptr<Ipv4L3Protocol> l3 = nodes.Get(i)->GetObject<Ipv4L3Protocol>();
        Ptr<ArpCache> cache = l3->GetInterface(l3->GetInterfaceForDevice(devices.Get(i)))->GetArpCache();
        for (uint32_t j = 0; j < nodes.GetN(); ++j)
        {
            if (i != j)
            {
                ArpCache::Entry* e = cache->Add(ifaces.GetAddress(j));
                e->SetMacAddress(devices.Get(j)->GetAddress());
                e->MarkPermanent();
            }
        }
    }
}

static Result
RunDiamond(const std::string& mode, bool failA, double lambda = 0.5)
{
    g_relay.clear();
    RngSeedManager::SetSeed(1);
    RngSeedManager::SetRun(1);
    NodeContainer n;
    n.Create(5); // S D A B C
    MobilityHelper mob;
    mob.SetMobilityModel("ns3::ConstantVelocityMobilityModel");
    mob.Install(n);
    // A leaves quickly, B slowly, C is static
    Vector pos[] = {{0, 0, 0}, {800, 0, 0}, {400, 100, 0}, {400, -100, 0}, {400, 0, 0}};
    Vector vel[] = {{0, 0, 0}, {0, 0, 0}, {0, 10, 0}, {0, -6, 0}, {0, 0, 0}};
    for (int i = 0; i < 5; ++i)
    {
        auto m = n.Get(i)->GetObject<ConstantVelocityMobilityModel>();
        m->SetPosition(pos[i]);
        m->SetVelocity(vel[i]);
    }
    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211a);
    wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                 "DataMode",
                                 StringValue("OfdmRate6Mbps"),
                                 "ControlMode",
                                 StringValue("OfdmRate6Mbps"));
    YansWifiChannelHelper ch;
    ch.SetPropagationDelay("ns3::ConstantSpeedPropagationDelayModel");
    ch.AddPropagationLoss("ns3::FriisPropagationLossModel", "Frequency", DoubleValue(5.15e9));
    YansWifiPhyHelper phy;
    phy.SetChannel(ch.Create());
    phy.Set("TxPowerStart", DoubleValue(20));
    phy.Set("TxPowerEnd", DoubleValue(20));
    phy.Set("RxSensitivity", DoubleValue(-82));
    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");
    auto dev = wifi.Install(phy, mac, n);
    AomdvmpHelper mp;
    mp.Set("SelMode", StringValue(mode));
    mp.Set("LinkRange", DoubleValue(550));
    mp.Set("Lambda", DoubleValue(lambda));
    InternetStackHelper inet;
    inet.SetRoutingHelper(mp);
    inet.Install(n);
    Ipv4AddressHelper a;
    a.SetBase("10.0.0.0", "255.255.255.0");
    auto ifs = a.Assign(dev);
    StaticArp(n, ifs, dev);
    UdpServerHelper srv(9000);
    auto sa = srv.Install(n.Get(1));
    UdpClientHelper cl(ifs.GetAddress(1), 9000);
    cl.SetAttribute("Interval", TimeValue(Seconds(0.05)));
    cl.SetAttribute("MaxPackets", UintegerValue(160));
    auto ca = cl.Install(n.Get(0));
    ca.Start(Seconds(3));
    for (uint32_t i = 0; i < 5; ++i)
    {
        n.Get(i)->GetObject<Ipv4L3Protocol>()->TraceConnectWithoutContext(
            "UnicastForward",
            MakeBoundCallback(&Forward, i));
    }
    if (failA)
    {
        for (uint32_t v : {2u, 3u}) // two of the three relays die while traffic is flowing
        {
            Simulator::Schedule(Seconds(5 + v),
                                &WifiPhy::SetOffMode,
                                DynamicCast<WifiNetDevice>(dev.Get(v))->GetPhy());
        }
    }
    Result r{};
    Simulator::Schedule(Seconds(3.5), [&]() {
        const auto& t = n.Get(0)->GetObject<aomdvmp::RoutingProtocol>()->GetTable().Snapshot();
        auto e = t.find(ifs.GetAddress(1));
        r.pathsAtS = e == t.end() ? 0 : e->second.GetPaths().size();
    });
    Simulator::Stop(Seconds(13));
    Simulator::Run();
    r.rx = DynamicCast<UdpServer>(sa.Get(0))->GetReceived();
    r.relayed = g_relay;
    Simulator::Destroy();
    return r;
}

int
main(int argc, char* argv[])
{
    using namespace aomdvmp;
    std::cout << "Route update rule\n";
    Ipv4InterfaceAddress self("10.0.0.9", "255.255.255.0");
    auto P = [](const char* nh, const char* lh, uint16_t h) {
        return PathEntry{Ipv4Address(nh), Ipv4Address(lh), h, Seconds(10), Seconds(10)};
    };
    RoutingTableEntry e(nullptr, "10.0.0.1", false, 0, self, 0, Ipv4Address(), Seconds(10));
    e.SetFlag(INVALID);
    Expect(e.OfferPath(5, 1, P("10.0.0.2", "10.0.0.2", 2), 3, 1) == PATH_ADDED, "first path");
    Expect(e.OfferPath(5, 1, P("10.0.0.3", "10.0.0.3", 2), 3, 1) == PATH_ADDED, "disjoint path");
    Expect(e.OfferPath(5, 1, P("10.0.0.4", "10.0.0.3", 2), 3, 1) == PATH_REJECTED, "shared last hop");
    Expect(e.OfferPath(5, 3, P("10.0.0.5", "10.0.0.5", 4), 3, 1) == PATH_REJECTED, "too long");
    Expect(e.Advertise() == 2, "advertised hop count is the longest path");
    Expect(e.OfferPath(5, 2, P("10.0.0.6", "10.0.0.6", 3), 3, 1) == PATH_REJECTED, "loop risk");
    Expect(e.OfferPath(4, 1, P("10.0.0.7", "10.0.0.7", 2), 3, 1) == PATH_REJECTED, "old sequence no.");
    Expect(e.OfferPath(6, 2, P("10.0.0.6", "10.0.0.6", 3), 3, 1) == PATH_ADDED &&
               e.GetPaths().size() == 1,
           "newer sequence number replaces all paths");
    Simulator::Destroy();

    std::cout << "Diamond topology\n";
    auto show = [](const Result& r) {
        std::cout << "        paths " << r.pathsAtS << ", received " << r.rx << "/160, relayed";
        for (auto [k, v] : r.relayed)
        {
            std::cout << " " << "SDABC"[k] << ":" << v;
        }
        std::cout << "\n";
    };
    Result mh = RunDiamond("minhop", false);
    show(mh);
    Expect(mh.pathsAtS >= 2, "AOMDV finds at least two paths");
    Expect(mh.rx >= 158, "all traffic delivered");
    Result rnd = RunDiamond("random", false);
    show(rnd);
    Expect(rnd.relayed.size() >= 2, "random selection uses several relays");
    Result ml = RunDiamond("maxllt", false);
    show(ml);
    Expect(ml.relayed[4] >= 159,
           "max-LLT uses the static relay C");
    Result p0 = RunDiamond("pfm", false, 0.5);
    show(p0);
    Result p50 = RunDiamond("pfm", false, 50);
    show(p50);
    Expect(p0.relayed != p50.relayed, "lambda changes the selection");
    Result f = RunDiamond("minhop", true);
    show(f);
    Expect(f.rx >= 155, "traffic survives two relay failures");
    std::cout << (g_fail ? "FAILED\n" : "ALL CHECKS PASSED\n");
    return g_fail;
}
