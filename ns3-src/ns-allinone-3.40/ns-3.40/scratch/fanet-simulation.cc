/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
/*
 * FANET/UAV Routing Protocol Simulation
 * ========================================
 * Protocols : AODV | DSDV | AOMDV | PMAODV
 * Experiments:
 *   E1 — Network Density  : --nNodes={20,30,40,50}
 *   E2 — UAV Speed        : --speedMean={10,20,30,40}
 *   E3 — Packet Size      : --packetSize={256,512,1024}
 *   E4 — Traffic Load     : --nFlows={5,10,15,20}
 *
 * Usage:
 *   ./ns3 run "fanet-simulation --protocol=AODV --run=1 \
 *              --nNodes=50 --speedMean=20 --packetSize=512 --nFlows=10 \
 *              --expTag=E1_n50 --outputDir=results"
 */

#include "ns3/core-module.h"
#include "ns3/network-module.h"
#include "ns3/internet-module.h"
#include "ns3/mobility-module.h"
#include "ns3/wifi-module.h"
#include "ns3/aodv-module.h"
#include "ns3/dsdv-module.h"
#include "ns3/aomdv-module.h"
#include "ns3/pm-aomdv-module.h"
#include "ns3/applications-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/ipv4-flow-classifier.h"

#include <iostream>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include <set>
#include <cmath>
#include <algorithm>
#include <random>
#include <numeric>
#include "ns3/udp-header.h"

using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("FanetSimulation");

// ============================================================================
// Configuration
// ============================================================================
struct SimConfig
{
  // Topology
  uint32_t    nNodes      = 50;
  double      areaX       = 2000.0;
  double      areaY       = 2000.0;
  double      areaZ       = 200.0;

  // Mobility (Gauss-Markov 3D)
  double      speedMean   = 20.0;    // m/s  ← E2 biến số
  double      speedStd    = 5.0;
  double      gmAlpha     = 0.75;

  // Traffic
  uint32_t    nFlows      = 10;      // ← E4 biến số
  uint32_t    packetSize  = 512;     // bytes ← E3 biến số
  double      packetRate  = 4.0;     // pkt/s per flow

  // Simulation
  double      simTime     = 300.0;
  uint32_t    runIndex    = 1;
  std::string protocol    = "AODV";
  std::string expTag      = "default";   // E1_n50, E2_v30, etc.
  std::string outputDir   = "results";
  uint32_t    nFailed      = 0;
  double      failFraction = 0.5;
};

// ============================================================================
// Gauss-Markov 3D Mobility
// ============================================================================
static void
SetupMobility (NodeContainer & nodes, const SimConfig & cfg)
{
  MobilityHelper mob;

  mob.SetPositionAllocator (
    "ns3::RandomBoxPositionAllocator",
    "X", StringValue ("ns3::UniformRandomVariable[Min=0|Max=" +
                      std::to_string (cfg.areaX) + "]"),
    "Y", StringValue ("ns3::UniformRandomVariable[Min=0|Max=" +
                      std::to_string (cfg.areaY) + "]"),
    "Z", StringValue ("ns3::UniformRandomVariable[Min=0|Max=" +
                      std::to_string (cfg.areaZ) + "]"));

  std::string velStr = "ns3::ConstantRandomVariable[Constant=" +
                       std::to_string (cfg.speedMean) + "]";
  std::string varStr = "ns3::NormalRandomVariable[Mean=0|Variance=" +
                       std::to_string (cfg.speedStd * cfg.speedStd) +
                       "|Bound=" + std::to_string (cfg.speedStd * 2) + "]";

  mob.SetMobilityModel (
    "ns3::GaussMarkovMobilityModel",
    "Bounds",          BoxValue (Box (0, cfg.areaX, 0, cfg.areaY, 0, cfg.areaZ)),
    "TimeStep",        TimeValue (MilliSeconds (100)),
    "Alpha",           DoubleValue (cfg.gmAlpha),
    "MeanVelocity",    StringValue (velStr),
    "MeanDirection",   StringValue ("ns3::UniformRandomVariable[Min=0|Max=6.283]"),
    "MeanPitch",       StringValue ("ns3::UniformRandomVariable[Min=-0.2|Max=0.2]"),
    "NormalVelocity",  StringValue (varStr),
    "NormalDirection", StringValue ("ns3::NormalRandomVariable[Mean=0|Variance=0.5|Bound=1.0]"),
    "NormalPitch",     StringValue ("ns3::NormalRandomVariable[Mean=0|Variance=0.02|Bound=0.05]"));

  mob.Install (nodes);
}

// ============================================================================
// WiFi — IEEE 802.11a @ 5.15 GHz
// ============================================================================
static NetDeviceContainer
SetupWifi (NodeContainer & nodes)
{
  WifiHelper wifi;
  wifi.SetStandard (WIFI_STANDARD_80211a);
  wifi.SetRemoteStationManager ("ns3::ConstantRateWifiManager",
                                "DataMode",    StringValue ("OfdmRate6Mbps"),
                                "ControlMode", StringValue ("OfdmRate6Mbps"));

  YansWifiChannelHelper channel;
  channel.SetPropagationDelay ("ns3::ConstantSpeedPropagationDelayModel");
  channel.AddPropagationLoss  ("ns3::FriisPropagationLossModel",
                               "Frequency", DoubleValue (5.15e9));

  YansWifiPhyHelper phy;
  phy.SetChannel (channel.Create ());
  phy.Set ("TxPowerStart",  DoubleValue (20.0));
  phy.Set ("TxPowerEnd",    DoubleValue (20.0));
  phy.Set ("RxSensitivity", DoubleValue (-82.0));

  WifiMacHelper mac;
  mac.SetType ("ns3::AdhocWifiMac");

  return wifi.Install (phy, mac, nodes);
}

// ============================================================================
// Routing Stack
// ============================================================================
static void
InstallRouting (NodeContainer & nodes, const std::string & proto,
                InternetStackHelper & internet)
{
  if (proto == "AODV")
    {
      AodvHelper aodv;
      internet.SetRoutingHelper (aodv);
    }
  else if (proto == "DSDV")
    {
      DsdvHelper dsdv;
      dsdv.Set ("PeriodicUpdateInterval", TimeValue (Seconds (5)));
      dsdv.Set ("SettlingTime",           TimeValue (Seconds (0)));
      internet.SetRoutingHelper (dsdv);
    }
  else if (proto == "AOMDV")
    {
      AomdvHelper aomdv;
      internet.SetRoutingHelper (aomdv);
    }
  else if (proto == "PMAOMDV")
    {
      PmAomdvHelper pmaomdv;
      internet.SetRoutingHelper (pmaomdv);
    }
  else if (proto == "PMAOMDV2")
    {
      // PM-AOMDV with max 2 paths (reduce NRL overhead)
      PmAomdvHelper pmaomdv;
      pmaomdv.Set ("MaxPaths", UintegerValue (2));
      internet.SetRoutingHelper (pmaomdv);
    }
  else if (proto == "MaxLLT")
    {
      // PM-AOMDV with deterministic max-LLT selection (ablation)
      PmAomdvHelper pmaomdv;
      pmaomdv.Set ("SelMode", StringValue ("maxllt"));
      internet.SetRoutingHelper (pmaomdv);
    }
  else if (proto == "PMAOMDV2M")
    {
      // PM-AOMDV with max 2 paths + max-LLT selection
      PmAomdvHelper pmaomdv;
      pmaomdv.Set ("MaxPaths", UintegerValue (2));
      pmaomdv.Set ("SelMode", StringValue ("maxllt"));
      internet.SetRoutingHelper (pmaomdv);
    }
  else
    {
      NS_FATAL_ERROR ("Unknown protocol: " << proto);
    }
}

// ============================================================================
// UDP CBR Traffic
// ============================================================================
static void
InstallTraffic (NodeContainer & nodes, Ipv4InterfaceContainer & ifaces,
                const SimConfig & cfg)
{
  Ptr<UniformRandomVariable> rng = CreateObject<UniformRandomVariable> ();
  rng->SetStream (cfg.runIndex * 1000 + 7);

  std::set<std::pair<uint32_t,uint32_t>> used;
  uint16_t port = 9000;

  uint32_t installed = 0;
  uint32_t attempts  = 0;

  while (installed < cfg.nFlows && attempts < cfg.nFlows * 10)
    {
      ++attempts;
      uint32_t src = rng->GetInteger (0, cfg.nNodes - 1);
      uint32_t dst = rng->GetInteger (0, cfg.nNodes - 1);
      if (src == dst || used.count ({src, dst})) continue;
      used.insert ({src, dst});

      // Sink
      PacketSinkHelper sink ("ns3::UdpSocketFactory",
                             InetSocketAddress (Ipv4Address::GetAny (), port));
      sink.Install (nodes.Get (dst)).Start (Seconds (0));

      // Source — CBR
      double bps = cfg.packetRate * cfg.packetSize * 8.0;
      OnOffHelper src_app ("ns3::UdpSocketFactory",
                           InetSocketAddress (ifaces.GetAddress (dst), port));
      src_app.SetConstantRate (DataRate (std::to_string ((uint64_t)bps) + "bps"));
      src_app.SetAttribute ("PacketSize", UintegerValue (cfg.packetSize));
      src_app.SetAttribute ("OnTime",  StringValue ("ns3::ConstantRandomVariable[Constant=1]"));
      src_app.SetAttribute ("OffTime", StringValue ("ns3::ConstantRandomVariable[Constant=0]"));

      ApplicationContainer app = src_app.Install (nodes.Get (src));
      double startT = 5.0 + installed * 0.3;
      app.Start (Seconds (startT));
      app.Stop  (Seconds (cfg.simTime - 2.0));

      ++installed;
      ++port;
    }

  NS_LOG_INFO ("Installed " << installed << " flows");
}

// ── Routing overhead counter ────────────────────────────────────────
static uint64_t g_ctrlTxBytes = 0;
static uint64_t g_ctrlTxPkts  = 0;

static void
CtrlPktTx (std::string, Ptr<const Packet> pkt, Ptr<Ipv4>, uint32_t)
{
  Ptr<Packet> cp = pkt->Copy ();
  Ipv4Header iph;
  cp->RemoveHeader (iph);
  if (iph.GetProtocol () != 17) return;
  UdpHeader udph;
  if (cp->RemoveHeader (udph) == 0) return;
  if (udph.GetDestinationPort () == 654)
    {
      g_ctrlTxBytes += pkt->GetSize ();
      ++g_ctrlTxPkts;
    }
}

// ============================================================================
// Collect and write metrics
// ============================================================================
static void

WriteMetrics (Ptr<FlowMonitor> monitor, Ptr<Ipv4FlowClassifier> classifier,
              const SimConfig & cfg)
{
  monitor->CheckForLostPackets ();
  const FlowMonitor::FlowStatsContainer & stats = monitor->GetFlowStats ();

  double sumPdr = 0, sumTput = 0, sumDelay = 0, sumJitter = 0;
  uint64_t totalTx = 0, totalRx = 0;
  uint32_t flows = 0;

  for (auto & kv : stats)
    {
      const auto & fs = kv.second;
      if (fs.txPackets == 0) continue;

      double pdr   = (double)fs.rxPackets / fs.txPackets;
      double tput  = fs.rxBytes * 8.0 / (cfg.simTime * 1000.0);   // kbps
      double delay = fs.rxPackets > 0
                     ? fs.delaySum.GetSeconds () / fs.rxPackets * 1000.0 : 0;
      double jit   = fs.rxPackets > 1
                     ? fs.jitterSum.GetSeconds () / (fs.rxPackets-1) * 1000.0 : 0;

      sumPdr    += pdr;   sumTput  += tput;
      sumDelay  += delay; sumJitter += jit;
      totalTx   += fs.txPackets;
      totalRx   += fs.rxPackets;
      ++flows;
    }

  if (flows == 0) { std::cerr << "[WARN] No flows\n"; return; }

  double globalPdr = totalTx > 0 ? (double)totalRx / totalTx : 0;
  double avgPdr    = sumPdr    / flows;
  double avgTput   = sumTput   / flows;
  double avgDelay  = sumDelay  / flows;
  double avgJitter = sumJitter / flows;

  // NRL = ctrl_pkts / data_pkts_received
  double nrl = (totalRx > 0)
               ? (double)g_ctrlTxPkts / (double)totalRx : 0.0;
  double dataRxB = 0;
  for (auto & kv : stats) dataRxB += (double)kv.second.rxBytes;
  double ctrlByteRatio = (dataRxB > 0) ? g_ctrlTxBytes / dataRxB : 0.0;

  // ── stdout ──
  std::cout << "\n========================================\n"
            << "  Protocol : " << cfg.protocol  << "\n"
            << "  ExpTag   : " << cfg.expTag    << "\n"
            << "  Run      : " << cfg.runIndex  << "\n"
            << "  Nodes    : " << cfg.nNodes    << "\n"
            << "  Speed    : " << cfg.speedMean << " m/s\n"
            << "  PktSize  : " << cfg.packetSize<< " B\n"
            << "  Flows    : " << flows          << "\n"
            << "----------------------------------------\n"
            << "  PDR (global)  : " << globalPdr * 100 << " %\n"
            << "  Throughput    : " << avgTput          << " kbps\n"
            << "  E2E Delay     : " << avgDelay         << " ms\n"
            << "  Jitter        : " << avgJitter        << " ms\n"
      << "  NRL         : " << nrl << "\n"
      << "  CtrlBytes   : " << g_ctrlTxBytes << " B\n"
            << "========================================\n";

  // ── CSV: outputDir/PROTOCOL_EXPTAG_metrics.csv ──
  std::string dir = cfg.outputDir + "/" + cfg.expTag;
  std::string mkCmd = "mkdir -p " + dir;
  if (system (mkCmd.c_str ()) != 0)
    std::cerr << "[WARN] mkdir failed\n";

  std::string csv = dir + "/" + cfg.protocol + "_metrics.csv";

  // Write header if new file
  {
    std::ifstream check (csv);
    if (!check.good ())
      {
        std::ofstream hdr (csv);
        hdr << "Protocol,ExpTag,Run,Nodes,SpeedMean,PacketSize,Flows,"
               "PDR_global,PDR_avg,Throughput_kbps,Delay_ms,Jitter_ms,NRL,CtrlBytes,CtrlPkts\n";
      }
  }

  std::ofstream ofs (csv, std::ios::app);
  ofs << cfg.protocol   << ","
      << cfg.expTag     << ","
      << cfg.runIndex   << ","
      << cfg.nNodes     << ","
      << cfg.speedMean  << ","
      << cfg.packetSize << ","
      << flows          << ","
      << globalPdr      << ","
      << avgPdr         << ","
      << avgTput        << ","
      << avgDelay       << ","
      << avgJitter      << ","
     << nrl            << ","
     << g_ctrlTxBytes  << ","
     << g_ctrlTxPkts   << "\n";
  ofs.close ();

  // ── FlowMonitor XML ──
  std::string xml = dir + "/" + cfg.protocol +
                    "_run" + std::to_string (cfg.runIndex) + ".xml";
  monitor->SerializeToXmlFile (xml, false, false);

  std::cout << "  CSV → " << csv << "\n";
}

// ============================================================================

// ── Static helper for node failure scheduling ───────────────────────────
static void SetNodeFailOff (Ptr<WifiPhy> phy) { phy->SetOffMode (); }

// Main
// ============================================================================
int


main (int argc, char * argv[])
{
  SimConfig cfg;

  CommandLine cmd (__FILE__);
  cmd.AddValue ("protocol",   "AODV|DSDV|AOMDV|PMAOMDV|PMAOMDV2|MaxLLT|PMAOMDV2M",     cfg.protocol);
  cmd.AddValue ("run",        "Seed/run index",               cfg.runIndex);
  cmd.AddValue ("nNodes",     "Number of UAV nodes",          cfg.nNodes);
  cmd.AddValue ("speedMean",  "Mean UAV speed (m/s)",         cfg.speedMean);
  cmd.AddValue ("packetSize", "UDP packet size (bytes)",      cfg.packetSize);
  cmd.AddValue ("nFlows",     "Number of UDP flows",          cfg.nFlows);
  cmd.AddValue ("simTime",    "Simulation time (s)",          cfg.simTime);
  cmd.AddValue ("expTag",     "Experiment tag (E1_n50 etc.)", cfg.expTag);
  cmd.AddValue ("outputDir",  "Base output directory",        cfg.outputDir);
  cmd.AddValue ("nFailed",     "Num UAVs failing mid-sim",   cfg.nFailed);
  cmd.AddValue ("failFraction","Fail time fraction (0-1)",   cfg.failFraction);
  cmd.Parse (argc, argv);

  RngSeedManager::SetSeed (cfg.runIndex * 137 + 42);
  RngSeedManager::SetRun  (cfg.runIndex);

  // ── Setup ──
  NodeContainer nodes;
  nodes.Create (cfg.nNodes);

  NetDeviceContainer devices = SetupWifi (nodes);
  SetupMobility (nodes, cfg);

  InternetStackHelper internet;
  InstallRouting (nodes, cfg.protocol, internet);
  internet.Install (nodes);
  Config::Connect ("/NodeList/*/$ns3::Ipv4L3Protocol/Tx",
                   MakeCallback (&CtrlPktTx));

  Ipv4AddressHelper addr;
  addr.SetBase ("10.1.0.0", "255.255.0.0");
  Ipv4InterfaceContainer ifaces = addr.Assign (devices);

  InstallTraffic (nodes, ifaces, cfg);

  // ── FlowMonitor ──
  FlowMonitorHelper fmh;
  Ptr<FlowMonitor> monitor = fmh.InstallAll ();

  // ── Progress ──

  std::cout << "\nStarting: " << cfg.protocol
            << " | " << cfg.expTag
            << " | run=" << cfg.runIndex
            << " | " << cfg.nNodes << " UAV"
            << " | speed=" << cfg.speedMean << "m/s"
            << " | pkt=" << cfg.packetSize << "B\n";

  Simulator::Stop (Seconds (cfg.simTime));
  g_ctrlTxBytes = 0;  g_ctrlTxPkts = 0;  // reset
  // ── Node Failure Scheduling ─────────────────────────────────────────────
  if (cfg.nFailed > 0 && cfg.failFraction > 0.0)
    {
      uint32_t totalNodes = nodes.GetN ();
      uint32_t nFail = std::min ((uint32_t)cfg.nFailed, totalNodes);

      // Shuffle node indices với seed từ run number
      std::vector<uint32_t> idx (totalNodes);
      std::iota (idx.begin (), idx.end (), 0);
      std::mt19937 rng_fail (cfg.runIndex * 7919u + 31337u);
      std::shuffle (idx.begin (), idx.end (), rng_fail);

      double failStart = cfg.simTime * cfg.failFraction;

      for (uint32_t k = 0; k < nFail; ++k)
        {
          Ptr<Node>         nd     = nodes.Get (idx[k]);
          Ptr<NetDevice>    dev    = nd->GetDevice (0);
          Ptr<WifiNetDevice> wdev  = DynamicCast<WifiNetDevice> (dev);
          if (!wdev) continue;

          Ptr<WifiPhy> phy = wdev->GetPhy ();
          double       ft  = failStart + k * 1.0;  // stagger 1s apart
          Simulator::Schedule (Seconds (ft), &SetNodeFailOff, phy);
        }
      NS_LOG_UNCOND ("[Failure] Scheduled " << nFail
        << " node failures starting at " << failStart << "s");
    }


  Simulator::Run ();

  Ptr<Ipv4FlowClassifier> fc =
    DynamicCast<Ipv4FlowClassifier> (fmh.GetClassifier ());
  WriteMetrics (monitor, fc, cfg);

  Simulator::Destroy ();
  return 0;
}
