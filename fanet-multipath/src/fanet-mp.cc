/*
 * FANET evaluation of AODV, AOMDV and PM-AOMDV.
 *
 * Metrics are taken at the application layer, i.e. from data packets only:
 *   PDR    = unique data packets received / data packets sent by the applications
 *   delay  = mean over received data packets of (reception time - generation time)
 *   jitter = mean |D(i) - D(i-1)| over consecutive received packets of a flow
 *   NRL    = routing packets transmitted (every hop counts) / data packets received
 * Mobility, traffic and failures use fixed random streams, so that all protocols see the same
 * scenario for a given seed and runs can be compared pairwise.
 */
#include "ns3/aodv-module.h"
#include "ns3/aomdvmp-module.h"
#include "ns3/applications-module.h"
#include "ns3/core-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/network-module.h"
#include "ns3/seq-ts-header.h"
#include "ns3/udp-header.h"
#include "ns3/wifi-module.h"

#include <algorithm>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <set>
#include <vector>

using namespace ns3;

struct Flow
{
    uint64_t tx{0};
    std::set<uint32_t> seen;
    double lastDelay{-1};
};

static std::vector<Flow> g_flows;
static std::vector<double> g_delays;
static double g_jitterSum = 0;
static uint64_t g_jitterN = 0;
static uint64_t g_ctrlPkts = 0;
static uint64_t g_ctrlBytes = 0;
static uint64_t g_type[6] = {0, 0, 0, 0, 0, 0}; // RREQ, RREP, RERR, ACK, HELLO, RWARN
static uint64_t g_ttlDrops = 0;
static uint64_t g_hopSum = 0;
static uint64_t g_hopN = 0;
static uint64_t g_dup = 0;

static void
AppTx(uint32_t flow, Ptr<const Packet>)
{
    g_flows[flow].tx++;
}

static void
AppRx(uint32_t flow, Ptr<const Packet> p)
{
    SeqTsHeader h;
    p->PeekHeader(h);
    Flow& f = g_flows[flow];
    if (!f.seen.insert(h.GetSeq()).second)
    {
        g_dup++;
        return;
    }
    double d = (Simulator::Now() - h.GetTs()).GetSeconds() * 1000;
    g_delays.push_back(d);
    if (f.lastDelay >= 0)
    {
        g_jitterSum += std::fabs(d - f.lastDelay);
        g_jitterN++;
    }
    f.lastDelay = d;
}

static void
IpTx(Ptr<const Packet> pkt, Ptr<Ipv4>, uint32_t)
{
    Ptr<Packet> p = pkt->Copy();
    Ipv4Header ip;
    p->RemoveHeader(ip);
    if (ip.GetProtocol() != 17 || p->GetSize() < 9)
    {
        return;
    }
    UdpHeader udp;
    p->RemoveHeader(udp);
    if (udp.GetDestinationPort() != 654)
    {
        return;
    }
    g_ctrlPkts++;
    g_ctrlBytes += pkt->GetSize();
    uint8_t t = 0;
    p->CopyData(&t, 1);
    if (t == 5)
    {
        g_type[5]++;
    }
    if (t >= 1 && t <= 4)
    {
        // a broadcast RREP is a HELLO
        g_type[(t == 2 && ip.GetTtl() == 1 && (ip.GetDestination().Get() & 0xff) == 0xff) ? 4
                                                                                         : t - 1]++;
    }
}

static void
IpDrop(const Ipv4Header& h, Ptr<const Packet> p, Ipv4L3Protocol::DropReason r, Ptr<Ipv4>, uint32_t)
{
    UdpHeader udp;
    if (r != Ipv4L3Protocol::DROP_TTL_EXPIRED || h.GetProtocol() != 17)
    {
        return;
    }
    p->PeekHeader(udp);
    if (udp.GetDestinationPort() >= 9000)
    {
        g_ttlDrops++;
    }
}

static void
IpDeliver(const Ipv4Header& h, Ptr<const Packet> p, uint32_t)
{
    if (h.GetProtocol() != 17)
    {
        return;
    }
    UdpHeader udp;
    p->PeekHeader(udp);
    if (udp.GetDestinationPort() >= 9000)
    {
        g_hopSum += 64 - h.GetTtl() + 1;
        g_hopN++;
    }
}

/// Test: the next hops of all nodes towards every destination must not form a cycle.
static uint64_t g_loopChecks = 0;
static uint64_t g_loops = 0;

static void
CheckLoops(NodeContainer nodes, Ipv4InterfaceContainer ifaces, bool verbose)
{
    uint32_t n = nodes.GetN();
    std::map<Ipv4Address, uint32_t> id;
    for (uint32_t i = 0; i < n; ++i)
    {
        id[ifaces.GetAddress(i)] = i;
    }
    for (uint32_t d = 0; d < n; ++d)
    {
        std::vector<std::vector<uint32_t>> next(n);
        for (uint32_t i = 0; i < n; ++i)
        {
            const auto& t = nodes.Get(i)->GetObject<aomdvmp::RoutingProtocol>()->GetTable();
            auto e = t.Snapshot().find(ifaces.GetAddress(d));
            if (i == d || e == t.Snapshot().end() || e->second.GetFlag() != aomdvmp::VALID)
            {
                continue;
            }
            for (const auto& p : e->second.GetPaths())
            {
                if (p.expire >= Simulator::Now())
                {
                    next[i].push_back(id[p.nextHop]);
                }
            }
        }
        g_loopChecks++;
        std::vector<int> color(n, 0);
        std::vector<uint32_t> stack;
        std::function<bool(uint32_t)> visit = [&](uint32_t v) {
            color[v] = 1;
            stack.push_back(v);
            for (uint32_t w : next[v])
            {
                if (color[w] == 1)
                {
                    stack.push_back(w);
                    return true;
                }
                if (color[w] == 0 && visit(w))
                {
                    return true;
                }
            }
            color[v] = 2;
            stack.pop_back();
            return false;
        };
        for (uint32_t i = 0; i < n; ++i)
        {
            stack.clear();
            if (color[i] == 0 && visit(i))
            {
                g_loops++;
                if (verbose)
                {
                    std::cerr << "LOOP t=" << Simulator::Now().GetSeconds() << " dst=" << d << ":";
                    for (uint32_t v : stack)
                    {
                        const auto& e = nodes.Get(v)
                                            ->GetObject<aomdvmp::RoutingProtocol>()
                                            ->GetTable()
                                            .Snapshot()
                                            .find(ifaces.GetAddress(d))
                                            ->second;
                        std::cerr << " " << v << "(seq" << (e.GetValidSeqNo() ? "" : "?")
                                  << e.GetSeqNo() << ",adv" << e.GetAdvertisedHop() << ",";
                        for (const auto& p : e.GetPaths())
                        {
                            std::cerr << id[p.nextHop] << "/" << p.hopCount << " ";
                        }
                        std::cerr << ")";
                    }
                    std::cerr << "\n";
                }
                break;
            }
        }
    }
    Simulator::Schedule(MilliSeconds(100), &CheckLoops, nodes, ifaces, verbose);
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

int
main(int argc, char* argv[])
{
    std::string protocol = "AOMDV";
    std::string tag = "test";
    std::string out = "results.csv";
    uint32_t nNodes = 50;
    uint32_t nFlows = 10;
    uint32_t nFailed = 0;
    uint32_t seed = 1;
    uint32_t packetSize = 512;
    double packetRate = 4;
    double speed = 15;
    double speedStd = 2;
    double alpha = 0.75;
    double timeStep = 1.0;
    double area = 2000;
    double height = 200;
    double simTime = 300;
    double lambda = 0.5;
    double beta = 1.0;
    double lMax = 100;
    double linkRange = 550;
    uint32_t maxPaths = 3;
    uint32_t maxHopDiff = 1;
    bool salvage = true;
    bool proactive = true;
    bool warning = true;
    double warnTime = 2;
    double sigDist = 520;
    double posError = 0;
    double velError = 0;
    double nakagami = 0;
    double minLinkLlt = 4;
    bool checkLoops = false;

    CommandLine cmd(__FILE__);
    cmd.AddValue("protocol", "AODV|AOMDV|PMAOMDV|MAXLLT|RANDOM|PREDICT|SIGNAL", protocol);
    cmd.AddValue("tag", "experiment tag", tag);
    cmd.AddValue("out", "CSV file (one line is appended)", out);
    cmd.AddValue("nNodes", "number of UAVs", nNodes);
    cmd.AddValue("nFlows", "number of CBR flows", nFlows);
    cmd.AddValue("nFailed", "UAVs that fail at half time", nFailed);
    cmd.AddValue("seed", "scenario seed", seed);
    cmd.AddValue("packetSize", "UDP payload (bytes)", packetSize);
    cmd.AddValue("packetRate", "packets per second and flow", packetRate);
    cmd.AddValue("speed", "mean speed (m/s)", speed);
    cmd.AddValue("speedStd", "standard deviation of the speed noise (m/s)", speedStd);
    cmd.AddValue("alpha", "Gauss-Markov memory", alpha);
    cmd.AddValue("timeStep", "Gauss-Markov time step (s)", timeStep);
    cmd.AddValue("area", "side of the square area (m)", area);
    cmd.AddValue("height", "height of the box (m)", height);
    cmd.AddValue("simTime", "simulated time (s)", simTime);
    cmd.AddValue("lambda", "PFM lambda", lambda);
    cmd.AddValue("beta", "PFM beta", beta);
    cmd.AddValue("lMax", "LLT normalisation (s)", lMax);
    cmd.AddValue("linkRange", "R_s of the LLT predictor (m)", linkRange);
    cmd.AddValue("maxPaths", "paths per destination", maxPaths);
    cmd.AddValue("maxHopDiff", "extra hops of alternatives", maxHopDiff);
    cmd.AddValue("salvage", "packet salvaging", salvage);
    cmd.AddValue("posError", "GPS position error per axis, std (m)", posError);
    cmd.AddValue("velError", "GPS velocity error per axis, std (m/s)", velError);
    cmd.AddValue("nakagami", "Nakagami fading parameter m (0: no fading)", nakagami);
    cmd.AddValue("sigDist", "SIGNAL: free-space distance that defines the power threshold (m)", sigDist);
    cmd.AddValue("proactive", "PREDICT: early route discovery", proactive);
    cmd.AddValue("warning", "PREDICT: early warnings by relays", warning);
    cmd.AddValue("warnTime", "PREDICT: warning time (s)", warnTime);
    cmd.AddValue("minLinkLlt", "PREDICT: link filter of early discoveries (s)", minLinkLlt);
    cmd.AddValue("checkLoops", "test loop freedom every 100 ms (stderr)", checkLoops);
    cmd.Parse(argc, argv);

    RngSeedManager::SetSeed(20260101);
    RngSeedManager::SetRun(seed);

    NodeContainer nodes;
    nodes.Create(nNodes);

    // ---- radio: 802.11a, 6 Mbps, 20 dBm, Friis; -82 dBm sensitivity gives about 580 m ----
    WifiHelper wifi;
    wifi.SetStandard(WIFI_STANDARD_80211a);
    wifi.SetRemoteStationManager("ns3::ConstantRateWifiManager",
                                 "DataMode",
                                 StringValue("OfdmRate6Mbps"),
                                 "ControlMode",
                                 StringValue("OfdmRate6Mbps"));
    YansWifiChannelHelper channel;
    channel.SetPropagationDelay("ns3::ConstantSpeedPropagationDelayModel");
    channel.AddPropagationLoss("ns3::FriisPropagationLossModel", "Frequency", DoubleValue(5.15e9));
    if (nakagami > 0)
    {
        channel.AddPropagationLoss("ns3::NakagamiPropagationLossModel",
                                   "m0",
                                   DoubleValue(nakagami),
                                   "m1",
                                   DoubleValue(nakagami),
                                   "m2",
                                   DoubleValue(nakagami));
    }
    YansWifiPhyHelper phy;
    Ptr<YansWifiChannel> chan = channel.Create();
    phy.SetChannel(chan);
    phy.Set("TxPowerStart", DoubleValue(20.0));
    phy.Set("TxPowerEnd", DoubleValue(20.0));
    phy.Set("RxSensitivity", DoubleValue(-82.0));
    WifiMacHelper mac;
    mac.SetType("ns3::AdhocWifiMac");
    NetDeviceContainer devices = wifi.Install(phy, mac, nodes);

    // ---- mobility ----
    auto uniform = [](double lo, double hi) {
        return StringValue("ns3::UniformRandomVariable[Min=" + std::to_string(lo) +
                           "|Max=" + std::to_string(hi) + "]");
    };
    MobilityHelper mob;
    Ptr<RandomBoxPositionAllocator> pos = CreateObject<RandomBoxPositionAllocator>();
    pos->SetAttribute("X", uniform(0, area));
    pos->SetAttribute("Y", uniform(0, area));
    pos->SetAttribute("Z", uniform(0, height));
    pos->AssignStreams(1000);
    mob.SetPositionAllocator(pos);
    mob.SetMobilityModel(
        "ns3::GaussMarkovMobilityModel",
        "Bounds",
        BoxValue(Box(0, area, 0, area, 0, height)),
        "TimeStep",
        TimeValue(Seconds(timeStep)),
        "Alpha",
        DoubleValue(alpha),
        "MeanVelocity",
        StringValue("ns3::ConstantRandomVariable[Constant=" + std::to_string(speed) + "]"),
        "MeanDirection",
        StringValue("ns3::UniformRandomVariable[Min=0|Max=6.283185307]"),
        "MeanPitch",
        StringValue("ns3::UniformRandomVariable[Min=-0.05|Max=0.05]"),
        "NormalVelocity",
        StringValue("ns3::NormalRandomVariable[Mean=0|Variance=" +
                    std::to_string(speedStd * speedStd) + "|Bound=" + std::to_string(3 * speedStd) +
                    "]"),
        "NormalDirection",
        StringValue("ns3::NormalRandomVariable[Mean=0|Variance=0.2|Bound=1.0]"),
        "NormalPitch",
        StringValue("ns3::NormalRandomVariable[Mean=0|Variance=0.01|Bound=0.05]"));
    mob.Install(nodes);
    mob.AssignStreams(nodes, 2000);

    // ---- routing ----
    InternetStackHelper internet;
    internet.SetIpv6StackInstall(false);
    AodvHelper aodv;
    AomdvmpHelper mp;
    if (protocol == "AODV")
    {
        internet.SetRoutingHelper(aodv);
    }
    else
    {
        std::string mode = protocol == "AOMDV"     ? "minhop"
                           : protocol == "PMAOMDV" ? "pfm"
                           : protocol == "MAXLLT"  ? "maxllt"
                           : protocol == "RANDOM"  ? "random"
                           : protocol == "PREDICT" ? "predictive"
                           : protocol == "SIGNAL"  ? "signal"
                                                   : "";
        NS_ABORT_MSG_IF(mode.empty(), "unknown protocol " << protocol);
        mp.Set("SelMode", StringValue(mode));
        mp.Set("Lambda", DoubleValue(lambda));
        mp.Set("Beta", DoubleValue(beta));
        mp.Set("LMax", DoubleValue(lMax));
        mp.Set("LinkRange", DoubleValue(linkRange));
        mp.Set("MaxPaths", UintegerValue(maxPaths));
        mp.Set("MaxHopDiff", UintegerValue(maxHopDiff));
        mp.Set("EnableSalvage", BooleanValue(salvage));
        mp.Set("PositionError", DoubleValue(posError));
        mp.Set("VelocityError", DoubleValue(velError));
        // Friis: received power at sigDist for 20 dBm at 5.15 GHz
        mp.Set("SignalThreshold",
               DoubleValue(20 + 20 * std::log10(299792458.0 / 5.15e9 / (4 * M_PI * sigDist))));
        mp.Set("EnableProactive", BooleanValue(proactive));
        mp.Set("EnableWarning", BooleanValue(warning));
        mp.Set("WarnTime", TimeValue(Seconds(warnTime)));
        mp.Set("MinLinkLlt", TimeValue(Seconds(minLinkLlt)));
        internet.SetRoutingHelper(mp);
    }
    internet.Install(nodes);
    if (protocol == "AODV")
    {
        aodv.AssignStreams(nodes, 100000);
    }
    else
    {
        mp.AssignStreams(nodes, 100000);
    }
    wifi.AssignStreams(devices, 200000);
    channel.AssignStreams(chan, 290000);
    internet.AssignStreams(nodes, 300000);

    Ipv4AddressHelper addr;
    addr.SetBase("10.1.0.0", "255.255.0.0");
    Ipv4InterfaceContainer ifaces = addr.Assign(devices);
    StaticArp(nodes, ifaces, devices);

    // ---- traffic: random distinct source-destination pairs ----
    Ptr<UniformRandomVariable> rng = CreateObject<UniformRandomVariable>();
    rng->SetStream(1);
    std::set<std::pair<uint32_t, uint32_t>> used;
    g_flows.resize(nFlows);
    double stop = simTime - 10; // leaves time for buffered packets
    while (used.size() < nFlows)
    {
        uint32_t s = rng->GetInteger(0, nNodes - 1);
        uint32_t d = rng->GetInteger(0, nNodes - 1);
        double offset = rng->GetValue(0, 1);
        if (s == d || !used.insert({s, d}).second)
        {
            continue;
        }
        uint32_t f = used.size() - 1;
        UdpServerHelper server(9000 + f);
        ApplicationContainer sa = server.Install(nodes.Get(d));
        sa.Start(Seconds(0));
        sa.Get(0)->TraceConnectWithoutContext("Rx", MakeBoundCallback(&AppRx, f));
        UdpClientHelper client(ifaces.GetAddress(d), 9000 + f);
        client.SetAttribute("MaxPackets", UintegerValue(4000000));
        client.SetAttribute("Interval", TimeValue(Seconds(1.0 / packetRate)));
        client.SetAttribute("PacketSize", UintegerValue(packetSize));
        ApplicationContainer ca = client.Install(nodes.Get(s));
        ca.Start(Seconds(10 + offset));
        ca.Stop(Seconds(stop));
        ca.Get(0)->TraceConnectWithoutContext("Tx", MakeBoundCallback(&AppTx, f));
    }

    // ---- failures ----
    Ptr<UniformRandomVariable> frng = CreateObject<UniformRandomVariable>();
    frng->SetStream(2);
    std::set<uint32_t> failed;
    while (failed.size() < std::min(nFailed, nNodes))
    {
        uint32_t v = frng->GetInteger(0, nNodes - 1);
        if (failed.insert(v).second)
        {
            Ptr<WifiPhy> wp = DynamicCast<WifiNetDevice>(devices.Get(v))->GetPhy();
            Simulator::Schedule(Seconds(simTime / 2 + failed.size() - 1), &WifiPhy::SetOffMode, wp);
        }
    }

    for (uint32_t i = 0; i < nNodes; ++i)
    {
        Ptr<Ipv4L3Protocol> l3 = nodes.Get(i)->GetObject<Ipv4L3Protocol>();
        l3->TraceConnectWithoutContext("Tx", MakeCallback(&IpTx));
        l3->TraceConnectWithoutContext("Drop", MakeCallback(&IpDrop));
        l3->TraceConnectWithoutContext("LocalDeliver", MakeCallback(&IpDeliver));
    }

    if (checkLoops && protocol != "AODV")
    {
        Simulator::Schedule(Seconds(1), &CheckLoops, nodes, ifaces, true);
    }

    Simulator::Stop(Seconds(simTime));
    Simulator::Run();
    if (checkLoops)
    {
        std::cerr << "loop checks: " << g_loopChecks << ", with a loop: " << g_loops << std::endl;
    }

    // ---- results ----
    uint64_t tx = 0;
    uint64_t rx = g_delays.size();
    double pdrFlowSum = 0;
    for (const auto& f : g_flows)
    {
        tx += f.tx;
        pdrFlowSum += f.tx ? double(f.seen.size()) / f.tx : 0;
    }
    std::sort(g_delays.begin(), g_delays.end());
    double sum = 0;
    for (double d : g_delays)
    {
        sum += d;
    }
    auto q = [&](double p) { return rx ? g_delays[std::min<size_t>(rx - 1, p * rx)] : 0.0; };
    aomdvmp::SelectionStats st;
    if (protocol != "AODV")
    {
        for (uint32_t i = 0; i < nNodes; ++i)
        {
            const auto& s = nodes.Get(i)->GetObject<aomdvmp::RoutingProtocol>()->GetSelectionStats();
            st.decisions += s.decisions;
            st.multi += s.multi;
            st.pathSum += s.pathSum;
            st.notShortest += s.notShortest;
            st.notFreshest += s.notFreshest;
            st.salvaged += s.salvaged;
            st.rreqOriginated += s.rreqOriginated;
            st.lltSum += s.lltSum;
            st.proactiveRreq += s.proactiveRreq;
            st.warnings += s.warnings;
            st.switched += s.switched;
        }
    }
    double dec = std::max<double>(1, st.decisions);
    double mul = std::max<double>(1, st.multi);

    std::string header =
        "protocol,tag,seed,nNodes,speed,nFlows,nFailed,alpha,area,lambda,beta,lMax,linkRange,"
        "maxPaths,salvage,tx,rx,pdr,pdr_flow,delay_ms,delay_p50_ms,delay_p95_ms,jitter_ms,"
        "throughput_kbps,ctrl_pkts,ctrl_bytes,nrl,nrl_bytes,rreq,rrep,rerr,ack,hello,hops,ttl_drops,"
        "dup_rx,paths_mean,multi_frac,not_shortest_frac,not_freshest_frac,llt_chosen,salvaged,"
        "proactive,warning,warnTime,minLinkLlt,rreq_orig,rreq_proactive,warnings,rwarn,switched,"
        "delay_p99_ms,late_100ms_pct,posError,velError,nakagami,sigDist";
    std::ostringstream row;
    row << protocol << ',' << tag << ',' << seed << ',' << nNodes << ',' << speed << ',' << nFlows
        << ',' << nFailed << ',' << alpha << ',' << area << ',' << lambda << ',' << beta << ','
        << lMax << ',' << linkRange << ',' << maxPaths << ',' << salvage << ',' << tx << ',' << rx
        << ',' << (tx ? 100.0 * rx / tx : 0) << ',' << 100 * pdrFlowSum / nFlows << ','
        << (rx ? sum / rx : 0) << ',' << q(0.5) << ',' << q(0.95) << ','
        << (g_jitterN ? g_jitterSum / g_jitterN : 0) << ','
        << rx * packetSize * 8.0 / (stop - 10) / 1000 << ',' << g_ctrlPkts << ',' << g_ctrlBytes
        << ',' << (rx ? double(g_ctrlPkts) / rx : 0) << ','
        << (rx ? double(g_ctrlBytes) / (rx * packetSize) : 0) << ',' << g_type[0] << ','
        << g_type[1] << ',' << g_type[2] << ',' << g_type[3] << ',' << g_type[4] << ','
        << (g_hopN ? double(g_hopSum) / g_hopN : 0) << ',' << g_ttlDrops << ',' << g_dup << ','
        << st.pathSum / dec << ',' << st.multi / dec << ',' << st.notShortest / mul << ','
        << st.notFreshest / mul << ',' << st.lltSum / mul << ',' << st.salvaged
        << ',' << proactive << ',' << warning << ',' << warnTime << ',' << minLinkLlt << ','
        << st.rreqOriginated << ',' << st.proactiveRreq << ',' << st.warnings << ',' << g_type[5]
        << ',' << st.switched << ',' << q(0.99) << ','
        << (rx ? 100.0 *
                     (g_delays.end() -
                      std::upper_bound(g_delays.begin(), g_delays.end(), 100.0)) /
                     rx
               : 0)
        << ',' << posError << ',' << velError << ',' << nakagami << ',' << sigDist;

    if (out == "-")
    {
        std::cout << header << "\n";
    }
    std::cout << row.str() << std::endl;
    if (out != "-")
    {
        // one write() of a complete line in append mode is safe with parallel jobs
        std::ofstream f(out, std::ios::app);
        f << row.str() + "\n";
    }
    Simulator::Destroy();
    return 0;
}
