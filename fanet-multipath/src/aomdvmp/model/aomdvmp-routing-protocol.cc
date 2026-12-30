/*
 * Copyright (c) 2009 IITP RAS
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation;
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 * Based on
 *      NS-2 AODV model developed by the CMU/MONARCH group and optimized and
 *      tuned by Samir Das and Mahesh Marina, University of Cincinnati;
 *
 *      AODV-UU implementation by Erik Nordström of Uppsala University
 *      https://web.archive.org/web/20100527072022/http://core.it.uu.se/core/index.php/AODV-UU
 *
 * Authors: Elena Buchatskaia <borovkovaes@iitp.ru>
 *          Pavel Boyko <boyko@iitp.ru>
 */
#define NS_LOG_APPEND_CONTEXT                                                                      \
    if (m_ipv4)                                                                                    \
    {                                                                                              \
        std::clog << "[node " << m_ipv4->GetObject<Node>()->GetId() << "] ";                       \
    }

#include "aomdvmp-routing-protocol.h"

#include "ns3/adhoc-wifi-mac.h"
#include "ns3/boolean.h"
#include "ns3/double.h"
#include "ns3/enum.h"
#include "ns3/inet-socket-address.h"
#include "ns3/llc-snap-header.h"
#include "ns3/log.h"
#include "ns3/mobility-model.h"
#include "ns3/pointer.h"
#include "ns3/random-variable-stream.h"
#include "ns3/string.h"
#include "ns3/trace-source-accessor.h"
#include "ns3/udp-header.h"
#include "ns3/udp-l4-protocol.h"
#include "ns3/udp-socket-factory.h"
#include "ns3/wifi-mpdu.h"
#include "ns3/wifi-net-device.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("AomdvmpRoutingProtocol");

namespace aomdvmp
{
NS_OBJECT_ENSURE_REGISTERED(RoutingProtocol);

/// UDP Port for AODV control traffic
const uint32_t RoutingProtocol::AODV_PORT = 654;

/**
 * \ingroup aomdvmp
 * \brief Tag used by AODV implementation
 */
class DeferredRouteOutputTag : public Tag
{
  public:
    /**
     * \brief Constructor
     * \param o the output interface
     */
    DeferredRouteOutputTag(int32_t o = -1)
        : Tag(),
          m_oif(o)
    {
    }

    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::aomdvmp::DeferredRouteOutputTag")
                                .SetParent<Tag>()
                                .SetGroupName("Aomdvmp")
                                .AddConstructor<DeferredRouteOutputTag>();
        return tid;
    }

    TypeId GetInstanceTypeId() const override
    {
        return GetTypeId();
    }

    /**
     * \brief Get the output interface
     * \return the output interface
     */
    int32_t GetInterface() const
    {
        return m_oif;
    }

    /**
     * \brief Set the output interface
     * \param oif the output interface
     */
    void SetInterface(int32_t oif)
    {
        m_oif = oif;
    }

    uint32_t GetSerializedSize() const override
    {
        return sizeof(int32_t);
    }

    void Serialize(TagBuffer i) const override
    {
        i.WriteU32(m_oif);
    }

    void Deserialize(TagBuffer i) override
    {
        m_oif = i.ReadU32();
    }

    void Print(std::ostream& os) const override
    {
        os << "DeferredRouteOutputTag: output interface = " << m_oif;
    }

  private:
    /// Positive if output device is fixed in RouteOutput
    int32_t m_oif;
};

NS_OBJECT_ENSURE_REGISTERED(DeferredRouteOutputTag);

/**
 * \ingroup aomdvmp
 * \brief Counts how often a packet has been salvaged
 */
class SalvageTag : public Tag
{
  public:
    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
    static TypeId GetTypeId()
    {
        static TypeId tid = TypeId("ns3::aomdvmp::SalvageTag")
                                .SetParent<Tag>()
                                .SetGroupName("Aomdvmp")
                                .AddConstructor<SalvageTag>();
        return tid;
    }

    TypeId GetInstanceTypeId() const override
    {
        return GetTypeId();
    }

    uint32_t GetSerializedSize() const override
    {
        return 1;
    }

    void Serialize(TagBuffer i) const override
    {
        i.WriteU8(m_count);
    }

    void Deserialize(TagBuffer i) override
    {
        m_count = i.ReadU8();
    }

    void Print(std::ostream& os) const override
    {
        os << "SalvageTag: " << uint32_t(m_count);
    }

    uint8_t m_count{0}; //!< number of salvage operations so far
};

NS_OBJECT_ENSURE_REGISTERED(SalvageTag);

//-----------------------------------------------------------------------------
RoutingProtocol::RoutingProtocol()
    : m_rreqRetries(2),
      m_ttlStart(1),
      m_ttlIncrement(2),
      m_ttlThreshold(7),
      m_timeoutBuffer(2),
      m_rreqRateLimit(10),
      m_rerrRateLimit(10),
      m_activeRouteTimeout(Seconds(3)),
      m_netDiameter(35),
      m_nodeTraversalTime(MilliSeconds(40)),
      m_netTraversalTime(Time((2 * m_netDiameter) * m_nodeTraversalTime)),
      m_pathDiscoveryTime(Time(2 * m_netTraversalTime)),
      m_myRouteTimeout(Time(2 * std::max(m_pathDiscoveryTime, m_activeRouteTimeout))),
      m_helloInterval(Seconds(1)),
      m_allowedHelloLoss(2),
      m_deletePeriod(Time(5 * std::max(m_activeRouteTimeout, m_helloInterval))),
      m_nextHopWait(m_nodeTraversalTime + MilliSeconds(10)),
      m_blackListTimeout(Time(m_rreqRetries * m_netTraversalTime)),
      m_maxQueueLen(64),
      m_maxQueueTime(Seconds(30)),
      m_destinationOnly(false),
      m_gratuitousReply(false),
      m_enableHello(false),
      m_selMode(SEL_MINHOP),
      m_lambda(0.5),
      m_beta(1.0),
      m_lMax(100.0),
      m_linkRange(250.0),
      m_maxPaths(3),
      m_maxHopDiff(1),
      m_enableSalvage(true),
      m_signalThreshold(-81.0),
      m_signalCount(3),
      m_enableProactive(true),
      m_enableWarning(true),
      m_warnTime(Seconds(2)),
      m_minLinkLlt(Seconds(4)),
      m_proactiveInterval(Seconds(1)),
      m_positionError(0),
      m_velocityError(0),
      m_noise(CreateObject<NormalRandomVariable>()),
      m_routingTable(m_deletePeriod),
      m_queue(m_maxQueueLen, m_maxQueueTime),
      m_requestId(0),
      m_seqNo(0),
      m_rreqIdCache(m_pathDiscoveryTime),
      m_dpd(m_pathDiscoveryTime),
      m_nb(m_helloInterval),
      m_rreqCount(0),
      m_rerrCount(0),
      m_htimer(Timer::CANCEL_ON_DESTROY),
      m_rreqRateLimitTimer(Timer::CANCEL_ON_DESTROY),
      m_rerrRateLimitTimer(Timer::CANCEL_ON_DESTROY),
      m_lastBcastTime(Seconds(0))
{
    m_nb.SetCallback(MakeCallback(&RoutingProtocol::SendRerrWhenBreaksLinkToNextHop, this));
}

TypeId
RoutingProtocol::GetTypeId()
{
    static TypeId tid =
        TypeId("ns3::aomdvmp::RoutingProtocol")
            .SetParent<Ipv4RoutingProtocol>()
            .SetGroupName("Aomdvmp")
            .AddConstructor<RoutingProtocol>()
            .AddAttribute("HelloInterval",
                          "HELLO messages emission interval.",
                          TimeValue(Seconds(1)),
                          MakeTimeAccessor(&RoutingProtocol::m_helloInterval),
                          MakeTimeChecker())
            .AddAttribute("TtlStart",
                          "Initial TTL value for RREQ.",
                          UintegerValue(1),
                          MakeUintegerAccessor(&RoutingProtocol::m_ttlStart),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("TtlIncrement",
                          "TTL increment for each attempt using the expanding ring search for RREQ "
                          "dissemination.",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_ttlIncrement),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("TtlThreshold",
                          "Maximum TTL value for expanding ring search, TTL = NetDiameter is used "
                          "beyond this value.",
                          UintegerValue(7),
                          MakeUintegerAccessor(&RoutingProtocol::m_ttlThreshold),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("TimeoutBuffer",
                          "Provide a buffer for the timeout.",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_timeoutBuffer),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("RreqRetries",
                          "Maximum number of retransmissions of RREQ to discover a route",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_rreqRetries),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("RreqRateLimit",
                          "Maximum number of RREQ per second.",
                          UintegerValue(10),
                          MakeUintegerAccessor(&RoutingProtocol::m_rreqRateLimit),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("RerrRateLimit",
                          "Maximum number of RERR per second.",
                          UintegerValue(10),
                          MakeUintegerAccessor(&RoutingProtocol::m_rerrRateLimit),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("NodeTraversalTime",
                          "Conservative estimate of the average one hop traversal time for packets "
                          "and should include "
                          "queuing delays, interrupt processing times and transfer times.",
                          TimeValue(MilliSeconds(40)),
                          MakeTimeAccessor(&RoutingProtocol::m_nodeTraversalTime),
                          MakeTimeChecker())
            .AddAttribute(
                "NextHopWait",
                "Period of our waiting for the neighbour's RREP_ACK = 10 ms + NodeTraversalTime",
                TimeValue(MilliSeconds(50)),
                MakeTimeAccessor(&RoutingProtocol::m_nextHopWait),
                MakeTimeChecker())
            .AddAttribute("ActiveRouteTimeout",
                          "Period of time during which the route is considered to be valid",
                          TimeValue(Seconds(3)),
                          MakeTimeAccessor(&RoutingProtocol::m_activeRouteTimeout),
                          MakeTimeChecker())
            .AddAttribute("MyRouteTimeout",
                          "Value of lifetime field in RREP generating by this node = 2 * "
                          "max(ActiveRouteTimeout, PathDiscoveryTime)",
                          TimeValue(Seconds(11.2)),
                          MakeTimeAccessor(&RoutingProtocol::m_myRouteTimeout),
                          MakeTimeChecker())
            .AddAttribute("BlackListTimeout",
                          "Time for which the node is put into the blacklist = RreqRetries * "
                          "NetTraversalTime",
                          TimeValue(Seconds(5.6)),
                          MakeTimeAccessor(&RoutingProtocol::m_blackListTimeout),
                          MakeTimeChecker())
            .AddAttribute("DeletePeriod",
                          "DeletePeriod is intended to provide an upper bound on the time for "
                          "which an upstream node A "
                          "can have a neighbor B as an active next hop for destination D, while B "
                          "has invalidated the route to D."
                          " = 5 * max (HelloInterval, ActiveRouteTimeout)",
                          TimeValue(Seconds(15)),
                          MakeTimeAccessor(&RoutingProtocol::m_deletePeriod),
                          MakeTimeChecker())
            .AddAttribute("NetDiameter",
                          "Net diameter measures the maximum possible number of hops between two "
                          "nodes in the network",
                          UintegerValue(35),
                          MakeUintegerAccessor(&RoutingProtocol::m_netDiameter),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute(
                "NetTraversalTime",
                "Estimate of the average net traversal time = 2 * NodeTraversalTime * NetDiameter",
                TimeValue(Seconds(2.8)),
                MakeTimeAccessor(&RoutingProtocol::m_netTraversalTime),
                MakeTimeChecker())
            .AddAttribute(
                "PathDiscoveryTime",
                "Estimate of maximum time needed to find route in network = 2 * NetTraversalTime",
                TimeValue(Seconds(5.6)),
                MakeTimeAccessor(&RoutingProtocol::m_pathDiscoveryTime),
                MakeTimeChecker())
            .AddAttribute("MaxQueueLen",
                          "Maximum number of packets that we allow a routing protocol to buffer.",
                          UintegerValue(64),
                          MakeUintegerAccessor(&RoutingProtocol::SetMaxQueueLen,
                                               &RoutingProtocol::GetMaxQueueLen),
                          MakeUintegerChecker<uint32_t>())
            .AddAttribute("MaxQueueTime",
                          "Maximum time packets can be queued (in seconds)",
                          TimeValue(Seconds(30)),
                          MakeTimeAccessor(&RoutingProtocol::SetMaxQueueTime,
                                           &RoutingProtocol::GetMaxQueueTime),
                          MakeTimeChecker())
            .AddAttribute("AllowedHelloLoss",
                          "Number of hello messages which may be loss for valid link.",
                          UintegerValue(2),
                          MakeUintegerAccessor(&RoutingProtocol::m_allowedHelloLoss),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("DestinationOnly",
                          "Indicates only the destination may respond to this RREQ.",
                          BooleanValue(false),
                          MakeBooleanAccessor(&RoutingProtocol::SetDestinationOnlyFlag,
                                              &RoutingProtocol::GetDestinationOnlyFlag),
                          MakeBooleanChecker())
            .AddAttribute("EnableHello",
                          "Indicates whether a hello messages enable.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::SetHelloEnable,
                                              &RoutingProtocol::GetHelloEnable),
                          MakeBooleanChecker())
            .AddAttribute("EnableBroadcast",
                          "Indicates whether a broadcast data packets forwarding enable.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::SetBroadcastEnable,
                                              &RoutingProtocol::GetBroadcastEnable),
                          MakeBooleanChecker())
            .AddAttribute("SelMode",
                          "Path selection rule.",
                          EnumValue(SEL_MINHOP),
                          MakeEnumAccessor(&RoutingProtocol::m_selMode),
                          MakeEnumChecker(SEL_MINHOP,
                                          "minhop",
                                          SEL_MAXLLT,
                                          "maxllt",
                                          SEL_RANDOM,
                                          "random",
                                          SEL_PFM,
                                          "pfm",
                                          SEL_PREDICTIVE,
                                          "predictive",
                                          SEL_SIGNAL,
                                          "signal"))
            .AddAttribute("SignalThreshold",
                          "Signal mode: a link is ending below this received power (dBm).",
                          DoubleValue(-81.0),
                          MakeDoubleAccessor(&RoutingProtocol::m_signalThreshold),
                          MakeDoubleChecker<double>())
            .AddAttribute("SignalCount",
                          "Signal mode: consecutive weak frames required to mark a link as ending.",
                          UintegerValue(3),
                          MakeUintegerAccessor(&RoutingProtocol::m_signalCount),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("PositionError",
                          "Standard deviation of the GPS position error per axis in metres.",
                          DoubleValue(0),
                          MakeDoubleAccessor(&RoutingProtocol::m_positionError),
                          MakeDoubleChecker<double>(0))
            .AddAttribute("VelocityError",
                          "Standard deviation of the GPS velocity error per axis in m/s.",
                          DoubleValue(0),
                          MakeDoubleAccessor(&RoutingProtocol::m_velocityError),
                          MakeDoubleChecker<double>(0))
            .AddAttribute("EnableProactive",
                          "Predictive mode: discover a new route before the current one breaks.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::m_enableProactive),
                          MakeBooleanChecker())
            .AddAttribute("EnableWarning",
                          "Predictive mode: relays warn the source about ending links.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::m_enableWarning),
                          MakeBooleanChecker())
            .AddAttribute("WarnTime",
                          "Predictive mode: residual lifetime below which a path is ending.",
                          TimeValue(Seconds(2)),
                          MakeTimeAccessor(&RoutingProtocol::m_warnTime),
                          MakeTimeChecker())
            .AddAttribute("MinLinkLlt",
                          "Predictive mode: proactive RREQs are not accepted over links with a "
                          "smaller residual lifetime (0 disables the filter).",
                          TimeValue(Seconds(4)),
                          MakeTimeAccessor(&RoutingProtocol::m_minLinkLlt),
                          MakeTimeChecker())
            .AddAttribute("ProactiveInterval",
                          "Minimum time between proactive discoveries or warnings per destination.",
                          TimeValue(Seconds(1)),
                          MakeTimeAccessor(&RoutingProtocol::m_proactiveInterval),
                          MakeTimeChecker())
            .AddAttribute("Lambda",
                          "Freshness decay of the PFM weight exp(-Lambda*(1-LLT/LMax))/hops^Beta.",
                          DoubleValue(0.5),
                          MakeDoubleAccessor(&RoutingProtocol::m_lambda),
                          MakeDoubleChecker<double>(0.0))
            .AddAttribute("Beta",
                          "Hop-count exponent of the PFM weight.",
                          DoubleValue(1.0),
                          MakeDoubleAccessor(&RoutingProtocol::m_beta),
                          MakeDoubleChecker<double>(0.0))
            .AddAttribute("LMax",
                          "LLT normalisation constant in seconds.",
                          DoubleValue(100.0),
                          MakeDoubleAccessor(&RoutingProtocol::m_lMax),
                          MakeDoubleChecker<double>(0.001))
            .AddAttribute("LinkRange",
                          "Link range R_s in metres used by the link lifetime predictor.",
                          DoubleValue(250.0),
                          MakeDoubleAccessor(&RoutingProtocol::m_linkRange),
                          MakeDoubleChecker<double>(1.0))
            .AddAttribute("MaxPaths",
                          "Maximum number of paths per destination.",
                          UintegerValue(3),
                          MakeUintegerAccessor(&RoutingProtocol::m_maxPaths),
                          MakeUintegerChecker<uint32_t>(1))
            .AddAttribute("MaxHopDiff",
                          "Maximum length difference between an alternative and the shortest path.",
                          UintegerValue(1),
                          MakeUintegerAccessor(&RoutingProtocol::m_maxHopDiff),
                          MakeUintegerChecker<uint16_t>())
            .AddAttribute("EnableSalvage",
                          "Re-send packets over an alternative path when the MAC reports a failure.",
                          BooleanValue(true),
                          MakeBooleanAccessor(&RoutingProtocol::m_enableSalvage),
                          MakeBooleanChecker())
            .AddAttribute("UniformRv",
                          "Access to the underlying UniformRandomVariable",
                          StringValue("ns3::UniformRandomVariable"),
                          MakePointerAccessor(&RoutingProtocol::m_uniformRandomVariable),
                          MakePointerChecker<UniformRandomVariable>());
    return tid;
}

void
RoutingProtocol::SetMaxQueueLen(uint32_t len)
{
    m_maxQueueLen = len;
    m_queue.SetMaxQueueLen(len);
}

void
RoutingProtocol::SetMaxQueueTime(Time t)
{
    m_maxQueueTime = t;
    m_queue.SetQueueTimeout(t);
}

RoutingProtocol::~RoutingProtocol()
{
}

void
RoutingProtocol::DoDispose()
{
    m_ipv4 = nullptr;
    for (auto iter = m_socketAddresses.begin(); iter != m_socketAddresses.end(); iter++)
    {
        iter->first->Close();
    }
    m_socketAddresses.clear();
    for (auto iter = m_socketSubnetBroadcastAddresses.begin();
         iter != m_socketSubnetBroadcastAddresses.end();
         iter++)
    {
        iter->first->Close();
    }
    m_socketSubnetBroadcastAddresses.clear();
    Ipv4RoutingProtocol::DoDispose();
}

void
RoutingProtocol::PrintRoutingTable(Ptr<OutputStreamWrapper> stream, Time::Unit unit) const
{
    *stream->GetStream() << "Node: " << m_ipv4->GetObject<Node>()->GetId()
                         << "; Time: " << Now().As(unit)
                         << ", Local time: " << m_ipv4->GetObject<Node>()->GetLocalTime().As(unit)
                         << ", AODV Routing table" << std::endl;

    m_routingTable.Print(stream, unit);
    *stream->GetStream() << std::endl;
}

int64_t
RoutingProtocol::AssignStreams(int64_t stream)
{
    NS_LOG_FUNCTION(this << stream);
    m_uniformRandomVariable->SetStream(stream);
    m_noise->SetStream(stream + 1);
    return 2;
}

void
RoutingProtocol::Start()
{
    NS_LOG_FUNCTION(this);
    if (m_enableHello)
    {
        m_nb.ScheduleTimer();
    }
    m_rreqRateLimitTimer.SetFunction(&RoutingProtocol::RreqRateLimitTimerExpire, this);
    m_rreqRateLimitTimer.Schedule(Seconds(1));

    m_rerrRateLimitTimer.SetFunction(&RoutingProtocol::RerrRateLimitTimerExpire, this);
    m_rerrRateLimitTimer.Schedule(Seconds(1));
}

// ---------------------------------------------------------------------------
// Link lifetime and path selection
// ---------------------------------------------------------------------------

LltExtension
RoutingProtocol::MakeExtension(double minLlt) const
{
    LltExtension e;
    Ptr<MobilityModel> mob = m_ipv4->GetObject<Node>()->GetObject<MobilityModel>();
    NS_ABORT_MSG_UNLESS(mob, "LLT-aware path selection needs a mobility model (GPS) on every node");
    Vector p = mob->GetPosition();
    Vector v = mob->GetVelocity();
    e.x = p.x;
    e.y = p.y;
    e.z = p.z;
    e.vx = v.x;
    e.vy = v.y;
    e.vz = v.z;
    if (m_positionError > 0)
    {
        for (double* c : {&e.x, &e.y, &e.z})
        {
            *c += m_positionError * m_noise->GetValue();
        }
    }
    if (m_velocityError > 0)
    {
        for (double* c : {&e.vx, &e.vy, &e.vz})
        {
            *c += m_velocityError * m_noise->GetValue();
        }
    }
    e.minLlt = std::max(0.0, std::min(minLlt, m_lMax));
    return e;
}

void
RoutingProtocol::LearnKinematics(Ipv4Address nb, const LltExtension& e)
{
    m_kinematics[nb] = Kinematics{e.x, e.y, e.z, e.vx, e.vy, e.vz, Simulator::Now()};
}

double
RoutingProtocol::LinkLifetime(Ipv4Address nb) const
{
    if (m_selMode == SEL_SIGNAL)
    {
        // no time estimate: a link is either ending or not
        const Signal* sig = FindSignal(nb);
        return (sig && sig->weak >= m_signalCount) ? 0.0 : m_lMax;
    }
    auto k = m_kinematics.find(nb);
    if (k == m_kinematics.end())
    {
        return 0.0; // nothing known about this link
    }
    Ptr<MobilityModel> mob = m_ipv4->GetObject<Node>()->GetObject<MobilityModel>();
    Vector p = mob->GetPosition();
    Vector v = mob->GetVelocity();
    double age = (Simulator::Now() - k->second.t).GetSeconds();
    // relative position and velocity, neighbour extrapolated to the present
    double dx = k->second.x + k->second.vx * age - p.x;
    double dy = k->second.y + k->second.vy * age - p.y;
    double dz = k->second.z + k->second.vz * age - p.z;
    double dvx = k->second.vx - v.x;
    double dvy = k->second.vy - v.y;
    double dvz = k->second.vz - v.z;
    double a = dvx * dvx + dvy * dvy + dvz * dvz;
    double b = 2 * (dx * dvx + dy * dvy + dz * dvz);
    double c = dx * dx + dy * dy + dz * dz - m_linkRange * m_linkRange;
    if (c > 0)
    {
        return 0.0; // already beyond the link range
    }
    if (a < 1e-9)
    {
        return m_lMax; // no relative motion
    }
    // c <= 0, hence the discriminant is non-negative and exactly one root is >= 0
    double t = (-b + std::sqrt(b * b - 4 * a * c)) / (2 * a);
    return std::max(0.0, std::min(t, m_lMax));
}

const RoutingProtocol::Signal*
RoutingProtocol::FindSignal(Ipv4Address nb) const
{
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    for (uint32_t i = 1; i < m_ipv4->GetNInterfaces(); ++i)
    {
        Ptr<ArpCache> arp = l3->GetInterface(i)->GetArpCache();
        ArpCache::Entry* e = arp ? arp->Lookup(nb) : nullptr;
        if (e && !e->IsExpired() && (e->IsAlive() || e->IsPermanent()))
        {
            auto s = m_signal.find(Mac48Address::ConvertFrom(e->GetMacAddress()));
            return s == m_signal.end() ? nullptr : &s->second;
        }
    }
    return nullptr;
}

bool
RoutingProtocol::IsLinkAdmitted(Ipv4Address nb) const
{
    if (m_selMode == SEL_SIGNAL)
    {
        // the power of the request itself decides (it is the latest frame from nb)
        const Signal* sig = FindSignal(nb);
        return m_minLinkLlt.IsZero() || !sig || sig->last >= m_signalThreshold;
    }
    return LinkLifetime(nb) >= m_minLinkLlt.GetSeconds();
}

void
RoutingProtocol::SniffRx(Ptr<const Packet> packet,
                         uint16_t freq,
                         WifiTxVector tx,
                         MpduInfo mpdu,
                         SignalNoiseDbm sn,
                         uint16_t staId)
{
    WifiMacHeader hdr;
    packet->PeekHeader(hdr);
    if (!hdr.IsData())
    {
        return; // acknowledgements do not carry the address of their transmitter
    }
    Signal& s = m_signal[hdr.GetAddr2()];
    s.last = sn.signal;
    s.weak = sn.signal < m_signalThreshold ? s.weak + 1 : 0;
}

double
RoutingProtocol::PathLifetime(const PathEntry& p) const
{
    double rest = (p.downstreamLlt - Simulator::Now()).GetSeconds();
    return std::max(0.0, std::min({rest, LinkLifetime(p.nextHop), m_lMax}));
}

int
RoutingProtocol::SelectPath(const RoutingTableEntry& rt, Ipv4Address exclude, bool count)
{
    const std::vector<PathEntry>& paths = rt.GetPaths();
    std::vector<int> cand;
    for (size_t i = 0; i < paths.size(); ++i)
    {
        if (paths[i].nextHop != exclude)
        {
            cand.push_back(i);
        }
    }
    if (cand.empty())
    {
        return -1;
    }
    int minHop = cand[0];
    int direct = -1;
    for (int i : cand)
    {
        if (paths[i].hopCount < paths[minHop].hopCount)
        {
            minHop = i;
        }
        if (paths[i].nextHop == rt.GetDestination())
        {
            direct = i;
        }
    }
    int sel = minHop;
    std::vector<double> llt;
    if (direct >= 0)
    {
        sel = direct; // the destination is a neighbour: no relay is needed
    }
    else if (cand.size() > 1)
    {
        if (UsesLlt() || IsPreemptive())
        {
            for (int i : cand)
            {
                llt.push_back(PathLifetime(paths[i]));
            }
        }
        switch (m_selMode)
        {
        case SEL_MINHOP:
            break;
        case SEL_RANDOM:
            sel = cand[m_uniformRandomVariable->GetInteger(0, cand.size() - 1)];
            break;
        case SEL_MAXLLT: {
            size_t best = 0;
            for (size_t k = 1; k < cand.size(); ++k)
            {
                if (llt[k] > llt[best] || (llt[k] == llt[best] && paths[cand[k]].hopCount <
                                                                      paths[cand[best]].hopCount))
                {
                    best = k;
                }
            }
            sel = cand[best];
            break;
        }
        case SEL_SIGNAL:
        case SEL_PREDICTIVE: {
            // shortest path that is not ending; if all are ending, the one that lasts longest
            double warn = m_warnTime.GetSeconds();
            int best = -1;
            size_t longest = 0;
            for (size_t k = 0; k < cand.size(); ++k)
            {
                if (llt[k] > llt[longest])
                {
                    longest = k;
                }
                if (llt[k] >= warn &&
                    (best < 0 || paths[cand[k]].hopCount < paths[cand[best]].hopCount))
                {
                    best = k;
                }
            }
            sel = cand[best >= 0 ? best : int(longest)];
            m_stats.switched += count && sel != minHop;
            break;
        }
        case SEL_PFM: {
            std::vector<double> w;
            double total = 0;
            for (size_t k = 0; k < cand.size(); ++k)
            {
                double ageFraction = 1.0 - llt[k] / m_lMax;
                w.push_back(std::exp(-m_lambda * ageFraction) /
                            std::pow(double(paths[cand[k]].hopCount), m_beta));
                total += w.back();
            }
            double u = m_uniformRandomVariable->GetValue(0.0, total);
            sel = cand.back();
            for (size_t k = 0; k < cand.size(); ++k)
            {
                if (u < w[k])
                {
                    sel = cand[k];
                    break;
                }
                u -= w[k];
            }
            break;
        }
        }
    }
    if (count && direct < 0)
    {
        m_stats.decisions++;
        m_stats.pathSum += paths.size();
        if (cand.size() > 1)
        {
            m_stats.multi++;
            m_stats.notShortest += paths[sel].hopCount > paths[minHop].hopCount;
            if (!llt.empty())
            {
                double l = PathLifetime(paths[sel]);
                m_stats.lltSum += l / m_lMax;
                m_stats.notFreshest += l < *std::max_element(llt.begin(), llt.end());
            }
        }
    }
    return sel;
}

Ptr<Ipv4Route>
RoutingProtocol::MakeRoute(const RoutingTableEntry& rt, Ipv4Address nextHop) const
{
    Ptr<Ipv4Route> r = Create<Ipv4Route>();
    r->SetDestination(rt.GetDestination());
    r->SetSource(rt.GetInterface().GetLocal());
    r->SetOutputDevice(rt.GetOutputDevice());
    r->SetGateway(nextHop);
    return r;
}

// ---------------------------------------------------------------------------
// Multipath route maintenance
// ---------------------------------------------------------------------------

RoutingProtocol::RequestRecord&
RoutingProtocol::GetRequestRecord(Ipv4Address origin, uint32_t id)
{
    Time now = Simulator::Now();
    if (m_requests.size() > 512)
    {
        for (auto i = m_requests.begin(); i != m_requests.end();)
        {
            i = (i->second.expire < now) ? m_requests.erase(i) : std::next(i);
        }
    }
    auto [i, isNew] = m_requests.try_emplace({origin, id}, RequestRecord{now, 0, 0, {}});
    i->second.expire = now + m_pathDiscoveryTime;
    return i->second;
}

void
RoutingProtocol::InstallNeighbor(Ipv4Address nb,
                                 Ipv4Address receiver,
                                 Time lifetime,
                                 bool seqValid,
                                 uint32_t seqNo)
{
    int32_t ifIndex = m_ipv4->GetInterfaceForAddress(receiver);
    Time never = Simulator::GetMaximumSimulationTime();
    PathEntry path{nb, receiver, 1, Simulator::Now() + lifetime, never};
    RoutingTableEntry rt;
    bool known = m_routingTable.LookupRoute(nb, rt);
    if (!known)
    {
        rt = RoutingTableEntry(m_ipv4->GetNetDevice(ifIndex),
                               nb,
                               false,
                               0,
                               m_ipv4->GetAddress(ifIndex, 0),
                               1,
                               Ipv4Address(),
                               lifetime);
    }
    bool wasValid = known && rt.GetFlag() == VALID;
    rt.SetOutputDevice(m_ipv4->GetNetDevice(ifIndex));
    rt.SetInterface(m_ipv4->GetAddress(ifIndex, 0));
    rt.SetDirectPath(path, seqValid, seqNo);
    if (known)
    {
        m_routingTable.Update(rt);
    }
    else
    {
        m_routingTable.AddRoute(rt);
    }
    if (!wasValid)
    {
        RouteBecameValid(nb);
    }
}

PathUpdate
RoutingProtocol::OfferRoute(Ipv4Address dst,
                            uint32_t seqNo,
                            uint16_t advHop,
                            Ipv4Address nextHop,
                            Ipv4Address lastHop,
                            Ipv4Address receiver,
                            Time lifetime,
                            double minLlt)
{
    int32_t ifIndex = m_ipv4->GetInterfaceForAddress(receiver);
    PathEntry path{nextHop,
                   (nextHop == dst || lastHop == Ipv4Address()) ? receiver : lastHop,
                   uint16_t(advHop + 1),
                   Simulator::Now() + lifetime,
                   Simulator::Now() + Seconds(minLlt)};
    if (nextHop == dst)
    {
        path.downstreamLlt = Simulator::GetMaximumSimulationTime();
    }
    RoutingTableEntry rt;
    bool known = m_routingTable.LookupRoute(dst, rt);
    if (!known)
    {
        rt = RoutingTableEntry(m_ipv4->GetNetDevice(ifIndex),
                               dst,
                               false,
                               0,
                               m_ipv4->GetAddress(ifIndex, 0),
                               advHop + 1,
                               Ipv4Address(),
                               lifetime);
        rt.SetFlag(INVALID);
    }
    rt.SetOutputDevice(m_ipv4->GetNetDevice(ifIndex));
    rt.SetInterface(m_ipv4->GetAddress(ifIndex, 0));
    PathUpdate result = rt.OfferPath(seqNo, advHop, path, m_maxPaths, m_maxHopDiff);
    if (known)
    {
        m_routingTable.Update(rt);
    }
    else if (result != PATH_REJECTED)
    {
        m_routingTable.AddRoute(rt);
    }
    return result;
}

void
RoutingProtocol::RouteBecameValid(Ipv4Address dst)
{
    auto t = m_addressReqTimer.find(dst);
    if (t != m_addressReqTimer.end())
    {
        t->second.Cancel();
        m_addressReqTimer.erase(t);
        SendPacketFromQueue(dst);
    }
}

void
RoutingProtocol::RefreshPath(Ipv4Address dst, Ipv4Address nextHop)
{
    RoutingTableEntry rt;
    if (m_routingTable.LookupValidRoute(dst, rt))
    {
        rt.RefreshPath(nextHop, m_activeRouteTimeout);
        m_routingTable.Update(rt);
    }
}

void
RoutingProtocol::Salvage(Ptr<Packet> packet, Ipv4Header header)
{
    RoutingTableEntry rt;
    if (header.GetTtl() < 2 || !m_routingTable.LookupValidRoute(header.GetDestination(), rt))
    {
        return;
    }
    SalvageTag tag;
    packet->RemovePacketTag(tag);
    if (tag.m_count >= 3)
    {
        return;
    }
    tag.m_count++;
    packet->AddPacketTag(tag);
    int i = SelectPath(rt, Ipv4Address(), false);
    if (i < 0)
    {
        return;
    }
    Ipv4Address nextHop = rt.GetPaths()[i].nextHop;
    header.SetTtl(header.GetTtl() - 1);
    m_stats.salvaged++;
    RefreshPath(header.GetDestination(), nextHop);
    m_ipv4->SendWithHeader(packet, header, MakeRoute(rt, nextHop));
}

Ptr<Ipv4Route>
RoutingProtocol::RouteOutput(Ptr<Packet> p,
                             const Ipv4Header& header,
                             Ptr<NetDevice> oif,
                             Socket::SocketErrno& sockerr)
{
    NS_LOG_FUNCTION(this << header << (oif ? oif->GetIfIndex() : 0));
    if (!p)
    {
        NS_LOG_DEBUG("Packet is == 0");
        return LoopbackRoute(header, oif); // later
    }
    if (m_socketAddresses.empty())
    {
        sockerr = Socket::ERROR_NOROUTETOHOST;
        NS_LOG_LOGIC("No aodv interfaces");
        Ptr<Ipv4Route> route;
        return route;
    }
    sockerr = Socket::ERROR_NOTERROR;
    Ptr<Ipv4Route> route;
    Ipv4Address dst = header.GetDestination();
    RoutingTableEntry rt;
    if (m_routingTable.LookupValidRoute(dst, rt))
    {
        // this protocol's own unicast messages are addressed to neighbours, i.e. direct paths,
        // and therefore never influence the selection counters below
        int sel = SelectPath(rt, Ipv4Address(), true);
        NS_ASSERT(sel >= 0);
        Ipv4Address nextHop = rt.GetPaths()[sel].nextHop;
        route = MakeRoute(rt, nextHop);
        if (oif && route->GetOutputDevice() != oif)
        {
            NS_LOG_DEBUG("Output device doesn't match. Dropped.");
            sockerr = Socket::ERROR_NOROUTETOHOST;
            return Ptr<Ipv4Route>();
        }
        RefreshPath(dst, nextHop);
        UpdateRouteLifeTime(nextHop, m_activeRouteTimeout);
        if (IsPreemptive() && nextHop != dst)
        {
            MaybeDiscoverEarly(dst, PathLifetime(rt.GetPaths()[sel]));
        }
        return route;
    }

    // Valid route not found, in this case we return loopback.
    // Actual route request will be deferred until packet will be fully formed,
    // routed to loopback, received from loopback and passed to RouteInput (see below)
    uint32_t iif = (oif ? m_ipv4->GetInterfaceForDevice(oif) : -1);
    DeferredRouteOutputTag tag(iif);
    NS_LOG_DEBUG("Valid Route not found");
    if (!p->PeekPacketTag(tag))
    {
        p->AddPacketTag(tag);
    }
    return LoopbackRoute(header, oif);
}

void
RoutingProtocol::DeferredRouteOutput(Ptr<const Packet> p,
                                     const Ipv4Header& header,
                                     UnicastForwardCallback ucb,
                                     ErrorCallback ecb)
{
    NS_LOG_FUNCTION(this << p << header);
    NS_ASSERT(p && p != Ptr<Packet>());

    QueueEntry newEntry(p, header, ucb, ecb);
    bool result = m_queue.Enqueue(newEntry);
    if (result)
    {
        NS_LOG_LOGIC("Add packet " << p->GetUid() << " to queue. Protocol "
                                   << (uint16_t)header.GetProtocol());
        RoutingTableEntry rt;
        bool result = m_routingTable.LookupRoute(header.GetDestination(), rt);
        if (!result || ((rt.GetFlag() != IN_SEARCH) && result))
        {
            NS_LOG_LOGIC("Send new RREQ for outbound packet to " << header.GetDestination());
            SendRequest(header.GetDestination());
        }
    }
}

bool
RoutingProtocol::RouteInput(Ptr<const Packet> p,
                            const Ipv4Header& header,
                            Ptr<const NetDevice> idev,
                            const UnicastForwardCallback& ucb,
                            const MulticastForwardCallback& mcb,
                            const LocalDeliverCallback& lcb,
                            const ErrorCallback& ecb)
{
    NS_LOG_FUNCTION(this << p->GetUid() << header.GetDestination() << idev->GetAddress());
    if (m_socketAddresses.empty())
    {
        NS_LOG_LOGIC("No aodv interfaces");
        return false;
    }
    NS_ASSERT(m_ipv4);
    NS_ASSERT(p);
    // Check if input device supports IP
    NS_ASSERT(m_ipv4->GetInterfaceForDevice(idev) >= 0);
    int32_t iif = m_ipv4->GetInterfaceForDevice(idev);

    Ipv4Address dst = header.GetDestination();
    Ipv4Address origin = header.GetSource();

    // Deferred route request
    if (idev == m_lo)
    {
        DeferredRouteOutputTag tag;
        if (p->PeekPacketTag(tag))
        {
            DeferredRouteOutput(p, header, ucb, ecb);
            return true;
        }
    }

    // Duplicate of own packet
    if (IsMyOwnAddress(origin))
    {
        return true;
    }

    // AODV is not a multicast routing protocol
    if (dst.IsMulticast())
    {
        return false;
    }

    // Broadcast local delivery/forwarding
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ipv4InterfaceAddress iface = j->second;
        if (m_ipv4->GetInterfaceForAddress(iface.GetLocal()) == iif)
        {
            if (dst == iface.GetBroadcast() || dst.IsBroadcast())
            {
                if (m_dpd.IsDuplicate(p, header))
                {
                    NS_LOG_DEBUG("Duplicated packet " << p->GetUid() << " from " << origin
                                                      << ". Drop.");
                    return true;
                }
                UpdateRouteLifeTime(origin, m_activeRouteTimeout);
                Ptr<Packet> packet = p->Copy();
                if (!lcb.IsNull())
                {
                    NS_LOG_LOGIC("Broadcast local delivery to " << iface.GetLocal());
                    lcb(p, header, iif);
                    // Fall through to additional processing
                }
                else
                {
                    NS_LOG_ERROR("Unable to deliver packet locally due to null callback "
                                 << p->GetUid() << " from " << origin);
                    ecb(p, header, Socket::ERROR_NOROUTETOHOST);
                }
                if (!m_enableBroadcast)
                {
                    return true;
                }
                if (header.GetProtocol() == UdpL4Protocol::PROT_NUMBER)
                {
                    UdpHeader udpHeader;
                    p->PeekHeader(udpHeader);
                    if (udpHeader.GetDestinationPort() == AODV_PORT)
                    {
                        // AODV packets sent in broadcast are already managed
                        return true;
                    }
                }
                if (header.GetTtl() > 1)
                {
                    NS_LOG_LOGIC("Forward broadcast. TTL " << (uint16_t)header.GetTtl());
                    RoutingTableEntry toBroadcast;
                    if (m_routingTable.LookupRoute(dst, toBroadcast))
                    {
                        Ptr<Ipv4Route> route = toBroadcast.GetRoute();
                        ucb(route, packet, header);
                    }
                    else
                    {
                        NS_LOG_DEBUG("No route to forward broadcast. Drop packet " << p->GetUid());
                    }
                }
                else
                {
                    NS_LOG_DEBUG("TTL exceeded. Drop packet " << p->GetUid());
                }
                return true;
            }
        }
    }

    // Unicast local delivery
    if (m_ipv4->IsDestinationAddress(dst, iif))
    {
        UpdateRouteLifeTime(origin, m_activeRouteTimeout);
        RoutingTableEntry toOrigin;
        if (m_routingTable.LookupValidRoute(origin, toOrigin))
        {
            UpdateRouteLifeTime(toOrigin.GetNextHop(), m_activeRouteTimeout);
            m_nb.Update(toOrigin.GetNextHop(), m_activeRouteTimeout);
        }
        if (!lcb.IsNull())
        {
            NS_LOG_LOGIC("Unicast local delivery to " << dst);
            lcb(p, header, iif);
        }
        else
        {
            NS_LOG_ERROR("Unable to deliver packet locally due to null callback "
                         << p->GetUid() << " from " << origin);
            ecb(p, header, Socket::ERROR_NOROUTETOHOST);
        }
        return true;
    }

    // Check if input device supports IP forwarding
    if (!m_ipv4->IsForwarding(iif))
    {
        NS_LOG_LOGIC("Forwarding disabled for this interface");
        ecb(p, header, Socket::ERROR_NOROUTETOHOST);
        return true;
    }

    // Forwarding
    return Forwarding(p, header, ucb, ecb);
}

bool
RoutingProtocol::Forwarding(Ptr<const Packet> p,
                            const Ipv4Header& header,
                            UnicastForwardCallback ucb,
                            ErrorCallback ecb)
{
    NS_LOG_FUNCTION(this);
    Ipv4Address dst = header.GetDestination();
    Ipv4Address origin = header.GetSource();
    m_routingTable.Purge();
    RoutingTableEntry toDst;
    if (m_routingTable.LookupRoute(dst, toDst))
    {
        if (toDst.GetFlag() == VALID)
        {
            int sel = SelectPath(toDst, Ipv4Address(), true);
            NS_ASSERT(sel >= 0);
            Ipv4Address nextHop = toDst.GetPaths()[sel].nextHop;
            Ptr<Ipv4Route> route = MakeRoute(toDst, nextHop);

            // Only the path in use is refreshed; unused alternatives age and expire.
            RefreshPath(dst, nextHop);
            UpdateRouteLifeTime(nextHop, m_activeRouteTimeout);
            UpdateRouteLifeTime(origin, m_activeRouteTimeout);
            m_nb.Update(nextHop, m_activeRouteTimeout);
            RoutingTableEntry toOrigin;
            if (m_routingTable.LookupValidRoute(origin, toOrigin))
            {
                UpdateRouteLifeTime(toOrigin.GetNextHop(), m_activeRouteTimeout);
                m_nb.Update(toOrigin.GetNextHop(), m_activeRouteTimeout);
            }

            if (IsPreemptive() && m_enableWarning)
            {
                double residual = LinkLifetime(nextHop);
                if (residual < m_warnTime.GetSeconds())
                {
                    SendWarning(dst, origin, residual);
                }
            }

            ucb(route, p, header);
            return true;
        }
        else
        {
            if (toDst.GetValidSeqNo())
            {
                SendRerrWhenNoRouteToForward(dst, toDst.GetSeqNo(), origin);
                NS_LOG_DEBUG("Drop packet " << p->GetUid() << " because no route to forward it.");
                return false;
            }
        }
    }
    NS_LOG_LOGIC("route not found to " << dst << ". Send RERR message.");
    NS_LOG_DEBUG("Drop packet " << p->GetUid() << " because no route to forward it.");
    SendRerrWhenNoRouteToForward(dst, 0, origin);
    return false;
}

void
RoutingProtocol::SetIpv4(Ptr<Ipv4> ipv4)
{
    NS_ASSERT(ipv4);
    NS_ASSERT(!m_ipv4);

    m_ipv4 = ipv4;

    // Create lo route. It is asserted that the only one interface up for now is loopback
    NS_ASSERT(m_ipv4->GetNInterfaces() == 1 &&
              m_ipv4->GetAddress(0, 0).GetLocal() == Ipv4Address("127.0.0.1"));
    m_lo = m_ipv4->GetNetDevice(0);
    NS_ASSERT(m_lo);
    // Remember lo route
    RoutingTableEntry rt(
        /*dev=*/m_lo,
        /*dst=*/Ipv4Address::GetLoopback(),
        /*vSeqNo=*/true,
        /*seqNo=*/0,
        /*iface=*/Ipv4InterfaceAddress(Ipv4Address::GetLoopback(), Ipv4Mask("255.0.0.0")),
        /*hops=*/1,
        /*nextHop=*/Ipv4Address::GetLoopback(),
        /*lifetime=*/Simulator::GetMaximumSimulationTime());
    m_routingTable.AddRoute(rt);

    Simulator::ScheduleNow(&RoutingProtocol::Start, this);
}

void
RoutingProtocol::NotifyInterfaceUp(uint32_t i)
{
    NS_LOG_FUNCTION(this << m_ipv4->GetAddress(i, 0).GetLocal());
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (l3->GetNAddresses(i) > 1)
    {
        NS_LOG_WARN("AODV does not work with more then one address per each interface.");
    }
    Ipv4InterfaceAddress iface = l3->GetAddress(i, 0);
    if (iface.GetLocal() == Ipv4Address("127.0.0.1"))
    {
        return;
    }

    // Create a socket to listen only on this interface
    Ptr<Socket> socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
    NS_ASSERT(socket);
    socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAodv, this));
    socket->BindToNetDevice(l3->GetNetDevice(i));
    socket->Bind(InetSocketAddress(iface.GetLocal(), AODV_PORT));
    socket->SetAllowBroadcast(true);
    socket->SetIpRecvTtl(true);
    m_socketAddresses.insert(std::make_pair(socket, iface));

    // create also a subnet broadcast socket
    socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
    NS_ASSERT(socket);
    socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAodv, this));
    socket->BindToNetDevice(l3->GetNetDevice(i));
    socket->Bind(InetSocketAddress(iface.GetBroadcast(), AODV_PORT));
    socket->SetAllowBroadcast(true);
    socket->SetIpRecvTtl(true);
    m_socketSubnetBroadcastAddresses.insert(std::make_pair(socket, iface));

    // Add local broadcast record to the routing table
    Ptr<NetDevice> dev = m_ipv4->GetNetDevice(m_ipv4->GetInterfaceForAddress(iface.GetLocal()));
    RoutingTableEntry rt(/*dev=*/dev,
                         /*dst=*/iface.GetBroadcast(),
                         /*vSeqNo=*/true,
                         /*seqNo=*/0,
                         /*iface=*/iface,
                         /*hops=*/1,
                         /*nextHop=*/iface.GetBroadcast(),
                         /*lifetime=*/Simulator::GetMaximumSimulationTime());
    m_routingTable.AddRoute(rt);

    if (l3->GetInterface(i)->GetArpCache())
    {
        m_nb.AddArpCache(l3->GetInterface(i)->GetArpCache());
    }

    // Allow neighbor manager use this interface for layer 2 feedback if possible
    Ptr<WifiNetDevice> wifi = dev->GetObject<WifiNetDevice>();
    if (!wifi)
    {
        return;
    }
    Ptr<WifiMac> mac = wifi->GetMac();
    if (!mac)
    {
        return;
    }

    if (m_selMode == SEL_SIGNAL)
    {
        wifi->GetPhy()->TraceConnectWithoutContext("MonitorSnifferRx",
                                                   MakeCallback(&RoutingProtocol::SniffRx, this));
    }
    mac->TraceConnectWithoutContext("DroppedMpdu",
                                    MakeCallback(&RoutingProtocol::NotifyTxError, this));
}

void
RoutingProtocol::NotifyTxError(WifiMacDropReason reason, Ptr<const WifiMpdu> mpdu)
{
    m_nb.GetTxErrorCallback()(mpdu->GetHeader());

    // AOMDV packet salvaging: use an alternative path if one is left
    if (!m_enableSalvage || reason != WIFI_MAC_DROP_REACHED_RETRY_LIMIT ||
        !mpdu->GetHeader().IsData() || mpdu->GetHeader().GetAddr1().IsGroup())
    {
        return;
    }
    Ptr<Packet> packet = mpdu->GetPacket()->Copy();
    LlcSnapHeader llc;
    if (packet->GetSize() < llc.GetSerializedSize() + 20)
    {
        return;
    }
    packet->RemoveHeader(llc);
    if (llc.GetType() != 0x0800)
    {
        return;
    }
    Ipv4Header ip;
    packet->RemoveHeader(ip);
    if (ip.GetProtocol() == UdpL4Protocol::PROT_NUMBER)
    {
        UdpHeader udp;
        packet->PeekHeader(udp);
        if (udp.GetDestinationPort() == AODV_PORT)
        {
            return;
        }
    }
    Simulator::ScheduleNow(&RoutingProtocol::Salvage, this, packet, ip);
}

void
RoutingProtocol::NotifyInterfaceDown(uint32_t i)
{
    NS_LOG_FUNCTION(this << m_ipv4->GetAddress(i, 0).GetLocal());

    // Disable layer 2 link state monitoring (if possible)
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    Ptr<NetDevice> dev = l3->GetNetDevice(i);
    Ptr<WifiNetDevice> wifi = dev->GetObject<WifiNetDevice>();
    if (wifi)
    {
        Ptr<WifiMac> mac = wifi->GetMac()->GetObject<AdhocWifiMac>();
        if (mac)
        {
            mac->TraceDisconnectWithoutContext("DroppedMpdu",
                                               MakeCallback(&RoutingProtocol::NotifyTxError, this));
            m_nb.DelArpCache(l3->GetInterface(i)->GetArpCache());
        }
    }

    // Close socket
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(m_ipv4->GetAddress(i, 0));
    NS_ASSERT(socket);
    socket->Close();
    m_socketAddresses.erase(socket);

    // Close socket
    socket = FindSubnetBroadcastSocketWithInterfaceAddress(m_ipv4->GetAddress(i, 0));
    NS_ASSERT(socket);
    socket->Close();
    m_socketSubnetBroadcastAddresses.erase(socket);

    if (m_socketAddresses.empty())
    {
        NS_LOG_LOGIC("No aodv interfaces");
        m_htimer.Cancel();
        m_nb.Clear();
        m_routingTable.Clear();
        return;
    }
    m_routingTable.DeleteAllRoutesFromInterface(m_ipv4->GetAddress(i, 0));
}

void
RoutingProtocol::NotifyAddAddress(uint32_t i, Ipv4InterfaceAddress address)
{
    NS_LOG_FUNCTION(this << " interface " << i << " address " << address);
    Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
    if (!l3->IsUp(i))
    {
        return;
    }
    if (l3->GetNAddresses(i) == 1)
    {
        Ipv4InterfaceAddress iface = l3->GetAddress(i, 0);
        Ptr<Socket> socket = FindSocketWithInterfaceAddress(iface);
        if (!socket)
        {
            if (iface.GetLocal() == Ipv4Address("127.0.0.1"))
            {
                return;
            }
            // Create a socket to listen only on this interface
            Ptr<Socket> socket =
                Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAodv, this));
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetLocal(), AODV_PORT));
            socket->SetAllowBroadcast(true);
            m_socketAddresses.insert(std::make_pair(socket, iface));

            // create also a subnet directed broadcast socket
            socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAodv, this));
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetBroadcast(), AODV_PORT));
            socket->SetAllowBroadcast(true);
            socket->SetIpRecvTtl(true);
            m_socketSubnetBroadcastAddresses.insert(std::make_pair(socket, iface));

            // Add local broadcast record to the routing table
            Ptr<NetDevice> dev =
                m_ipv4->GetNetDevice(m_ipv4->GetInterfaceForAddress(iface.GetLocal()));
            RoutingTableEntry rt(/*dev=*/dev,
                                 /*dst=*/iface.GetBroadcast(),
                                 /*vSeqNo=*/true,
                                 /*seqNo=*/0,
                                 /*iface=*/iface,
                                 /*hops=*/1,
                                 /*nextHop=*/iface.GetBroadcast(),
                                 /*lifetime=*/Simulator::GetMaximumSimulationTime());
            m_routingTable.AddRoute(rt);
        }
    }
    else
    {
        NS_LOG_LOGIC("AODV does not work with more then one address per each interface. Ignore "
                     "added address");
    }
}

void
RoutingProtocol::NotifyRemoveAddress(uint32_t i, Ipv4InterfaceAddress address)
{
    NS_LOG_FUNCTION(this);
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(address);
    if (socket)
    {
        m_routingTable.DeleteAllRoutesFromInterface(address);
        socket->Close();
        m_socketAddresses.erase(socket);

        Ptr<Socket> unicastSocket = FindSubnetBroadcastSocketWithInterfaceAddress(address);
        if (unicastSocket)
        {
            unicastSocket->Close();
            m_socketAddresses.erase(unicastSocket);
        }

        Ptr<Ipv4L3Protocol> l3 = m_ipv4->GetObject<Ipv4L3Protocol>();
        if (l3->GetNAddresses(i))
        {
            Ipv4InterfaceAddress iface = l3->GetAddress(i, 0);
            // Create a socket to listen only on this interface
            Ptr<Socket> socket =
                Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAodv, this));
            // Bind to any IP address so that broadcasts can be received
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetLocal(), AODV_PORT));
            socket->SetAllowBroadcast(true);
            socket->SetIpRecvTtl(true);
            m_socketAddresses.insert(std::make_pair(socket, iface));

            // create also a unicast socket
            socket = Socket::CreateSocket(GetObject<Node>(), UdpSocketFactory::GetTypeId());
            NS_ASSERT(socket);
            socket->SetRecvCallback(MakeCallback(&RoutingProtocol::RecvAodv, this));
            socket->BindToNetDevice(l3->GetNetDevice(i));
            socket->Bind(InetSocketAddress(iface.GetBroadcast(), AODV_PORT));
            socket->SetAllowBroadcast(true);
            socket->SetIpRecvTtl(true);
            m_socketSubnetBroadcastAddresses.insert(std::make_pair(socket, iface));

            // Add local broadcast record to the routing table
            Ptr<NetDevice> dev =
                m_ipv4->GetNetDevice(m_ipv4->GetInterfaceForAddress(iface.GetLocal()));
            RoutingTableEntry rt(/*dev=*/dev,
                                 /*dst=*/iface.GetBroadcast(),
                                 /*vSeqNo=*/true,
                                 /*seqNo=*/0,
                                 /*iface=*/iface,
                                 /*hops=*/1,
                                 /*nextHop=*/iface.GetBroadcast(),
                                 /*lifetime=*/Simulator::GetMaximumSimulationTime());
            m_routingTable.AddRoute(rt);
        }
        if (m_socketAddresses.empty())
        {
            NS_LOG_LOGIC("No aodv interfaces");
            m_htimer.Cancel();
            m_nb.Clear();
            m_routingTable.Clear();
            return;
        }
    }
    else
    {
        NS_LOG_LOGIC("Remove address not participating in AODV operation");
    }
}

bool
RoutingProtocol::IsMyOwnAddress(Ipv4Address src)
{
    NS_LOG_FUNCTION(this << src);
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ipv4InterfaceAddress iface = j->second;
        if (src == iface.GetLocal())
        {
            return true;
        }
    }
    return false;
}

Ptr<Ipv4Route>
RoutingProtocol::LoopbackRoute(const Ipv4Header& hdr, Ptr<NetDevice> oif) const
{
    NS_LOG_FUNCTION(this << hdr);
    NS_ASSERT(m_lo);
    Ptr<Ipv4Route> rt = Create<Ipv4Route>();
    rt->SetDestination(hdr.GetDestination());
    //
    // Source address selection here is tricky.  The loopback route is
    // returned when AODV does not have a route; this causes the packet
    // to be looped back and handled (cached) in RouteInput() method
    // while a route is found. However, connection-oriented protocols
    // like TCP need to create an endpoint four-tuple (src, src port,
    // dst, dst port) and create a pseudo-header for checksumming.  So,
    // AODV needs to guess correctly what the eventual source address
    // will be.
    //
    // For single interface, single address nodes, this is not a problem.
    // When there are possibly multiple outgoing interfaces, the policy
    // implemented here is to pick the first available AODV interface.
    // If RouteOutput() caller specified an outgoing interface, that
    // further constrains the selection of source address
    //
    auto j = m_socketAddresses.begin();
    if (oif)
    {
        // Iterate to find an address on the oif device
        for (j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
        {
            Ipv4Address addr = j->second.GetLocal();
            int32_t interface = m_ipv4->GetInterfaceForAddress(addr);
            if (oif == m_ipv4->GetNetDevice(static_cast<uint32_t>(interface)))
            {
                rt->SetSource(addr);
                break;
            }
        }
    }
    else
    {
        rt->SetSource(j->second.GetLocal());
    }
    NS_ASSERT_MSG(rt->GetSource() != Ipv4Address(), "Valid AODV source address not found");
    rt->SetGateway(Ipv4Address("127.0.0.1"));
    rt->SetOutputDevice(m_lo);
    return rt;
}

void
RoutingProtocol::SendRequest(Ipv4Address dst)
{
    NS_LOG_FUNCTION(this << dst);
    RoutingTableEntry current;
    if (m_routingTable.LookupValidRoute(dst, current))
    {
        // a rate-limited (postponed) request became unnecessary meanwhile
        SendPacketFromQueue(dst);
        return;
    }
    // A node SHOULD NOT originate more than RREQ_RATELIMIT RREQ messages per second.
    if (m_rreqCount == m_rreqRateLimit)
    {
        Simulator::Schedule(m_rreqRateLimitTimer.GetDelayLeft() + MicroSeconds(100),
                            &RoutingProtocol::SendRequest,
                            this,
                            dst);
        return;
    }
    else
    {
        m_rreqCount++;
    }
    // Create RREQ header
    RreqHeader rreqHeader;
    rreqHeader.SetDst(dst);

    RoutingTableEntry rt;
    // Using the Hop field in Routing Table to manage the expanding ring search
    uint16_t ttl = m_ttlStart;
    if (m_routingTable.LookupRoute(dst, rt))
    {
        if (rt.GetFlag() != IN_SEARCH)
        {
            ttl = std::min<uint16_t>(rt.GetHop() + m_ttlIncrement, m_netDiameter);
        }
        else
        {
            ttl = rt.GetHop() + m_ttlIncrement;
            if (ttl > m_ttlThreshold)
            {
                ttl = m_netDiameter;
            }
        }
        if (ttl == m_netDiameter)
        {
            rt.IncrementRreqCnt();
        }
        if (rt.GetValidSeqNo())
        {
            rreqHeader.SetDstSeqno(rt.GetSeqNo());
        }
        else
        {
            rreqHeader.SetUnknownSeqno(true);
        }
        rt.ClearPaths();
        rt.SetHop(ttl);
        rt.SetFlag(IN_SEARCH);
        rt.SetLifeTime(m_pathDiscoveryTime);
        m_routingTable.Update(rt);
    }
    else
    {
        rreqHeader.SetUnknownSeqno(true);
        Ptr<NetDevice> dev = nullptr;
        RoutingTableEntry newEntry(/*dev=*/dev,
                                   /*dst=*/dst,
                                   /*vSeqNo=*/false,
                                   /*seqNo=*/0,
                                   /*iface=*/Ipv4InterfaceAddress(),
                                   /*hops=*/ttl,
                                   /*nextHop=*/Ipv4Address(),
                                   /*lifetime=*/m_pathDiscoveryTime);
        // Check if TtlStart == NetDiameter
        if (ttl == m_netDiameter)
        {
            newEntry.IncrementRreqCnt();
        }
        newEntry.SetFlag(IN_SEARCH);
        m_routingTable.AddRoute(newEntry);
    }

    if (m_destinationOnly)
    {
        rreqHeader.SetDestinationOnly(true);
    }

    m_seqNo++;
    rreqHeader.SetOriginSeqno(m_seqNo);
    m_requestId++;
    rreqHeader.SetId(m_requestId);
    m_stats.rreqOriginated++;
    if (UsesLlt())
    {
        rreqHeader.SetExtension(MakeExtension(m_lMax));
    }

    BroadcastRequest(rreqHeader, ttl);
    ScheduleRreqRetry(dst);
}

void
RoutingProtocol::BroadcastRequest(RreqHeader rreqHeader, uint16_t ttl)
{
    // Send RREQ as subnet directed broadcast from each interface used by aodv
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;

        rreqHeader.SetOrigin(iface.GetLocal());
        m_rreqIdCache.IsDuplicate(iface.GetLocal(), m_requestId);

        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(ttl);
        packet->AddPacketTag(tag);
        packet->AddHeader(rreqHeader);
        TypeHeader tHeader(AODVTYPE_RREQ);
        packet->AddHeader(tHeader);
        // Send to all-hosts broadcast if on /32 addr, subnet-directed otherwise
        Ipv4Address destination;
        if (iface.GetMask() == Ipv4Mask::GetOnes())
        {
            destination = Ipv4Address("255.255.255.255");
        }
        else
        {
            destination = iface.GetBroadcast();
        }
        NS_LOG_DEBUG("Send RREQ with id " << rreqHeader.GetId() << " to socket");
        m_lastBcastTime = Simulator::Now();
        Simulator::Schedule(Time(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10))),
                            &RoutingProtocol::SendTo,
                            this,
                            socket,
                            packet,
                            destination);
    }
}

void
RoutingProtocol::MaybeDiscoverEarly(Ipv4Address dst, double residual)
{
    RoutingTableEntry rt;
    if (!m_enableProactive || residual >= m_warnTime.GetSeconds() ||
        !m_routingTable.LookupValidRoute(dst, rt))
    {
        return;
    }
    Time now = Simulator::Now();
    auto last = m_lastProactive.find(dst);
    if (last != m_lastProactive.end() && now - last->second < m_proactiveInterval)
    {
        return;
    }
    if (m_rreqCount >= m_rreqRateLimit)
    {
        return; // the RREQ rate limit of RFC 3561 also covers proactive requests
    }
    m_rreqCount++;
    m_lastProactive[dst] = now;
    SendProactiveRequest(dst, rt.GetHop());
}

void
RoutingProtocol::SendProactiveRequest(Ipv4Address dst, uint16_t hops)
{
    NS_LOG_FUNCTION(this << dst << hops);
    RoutingTableEntry rt;
    m_routingTable.LookupRoute(dst, rt);
    RreqHeader rreqHeader;
    rreqHeader.SetDst(dst);
    if (rt.GetValidSeqNo())
    {
        rreqHeader.SetDstSeqno(rt.GetSeqNo());
    }
    else
    {
        rreqHeader.SetUnknownSeqno(true);
    }
    // Only the destination answers: cached routes may contain the link that is about to break
    rreqHeader.SetDestinationOnly(true);
    rreqHeader.SetProactive();
    m_seqNo++;
    rreqHeader.SetOriginSeqno(m_seqNo);
    m_requestId++;
    rreqHeader.SetId(m_requestId);
    if (UsesLlt())
    {
        rreqHeader.SetExtension(MakeExtension(m_lMax));
    }
    m_stats.rreqOriginated++;
    m_stats.proactiveRreq++;
    BroadcastRequest(rreqHeader, std::min<uint16_t>(hops + m_ttlIncrement, m_netDiameter));
}

void
RoutingProtocol::SendWarning(Ipv4Address dst, Ipv4Address origin, double residual)
{
    Time now = Simulator::Now();
    auto [last, isNew] = m_lastWarning.try_emplace({dst, origin}, now);
    if (!isNew && now - last->second < m_proactiveInterval)
    {
        return;
    }
    last->second = now;
    RoutingTableEntry toOrigin;
    if (!m_routingTable.LookupValidRoute(origin, toOrigin))
    {
        return;
    }
    m_stats.warnings++;
    int sel = SelectPath(toOrigin, Ipv4Address(), false);
    Ptr<Packet> packet = Create<Packet>();
    SocketIpTtlTag tag;
    tag.SetTtl(1);
    packet->AddPacketTag(tag);
    packet->AddHeader(WarningHeader(dst, origin, residual));
    packet->AddHeader(TypeHeader(AODVTYPE_RWARN));
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(toOrigin.GetInterface());
    NS_ASSERT(socket);
    socket->SendTo(packet, 0, InetSocketAddress(toOrigin.GetPaths()[sel].nextHop, AODV_PORT));
}

void
RoutingProtocol::RecvWarning(Ptr<Packet> p, Ipv4Address sender)
{
    WarningHeader w;
    p->RemoveHeader(w);
    RoutingTableEntry rt;
    if (!IsPreemptive() || !m_routingTable.LookupValidRoute(w.m_dst, rt))
    {
        return;
    }
    rt.LimitDownstreamLlt(sender, Simulator::Now() + Seconds(w.m_residual));
    m_routingTable.Update(rt);
    // An alternative that is not ending makes a discovery or a further warning unnecessary
    int sel = SelectPath(rt, Ipv4Address(), false);
    if (rt.GetPaths()[sel].nextHop == w.m_dst)
    {
        return;
    }
    double residual = PathLifetime(rt.GetPaths()[sel]);
    if (residual >= m_warnTime.GetSeconds())
    {
        return;
    }
    if (IsMyOwnAddress(w.m_origin))
    {
        MaybeDiscoverEarly(w.m_dst, residual);
    }
    else
    {
        SendWarning(w.m_dst, w.m_origin, residual);
    }
}

void
RoutingProtocol::SendTo(Ptr<Socket> socket, Ptr<Packet> packet, Ipv4Address destination)
{
    socket->SendTo(packet, 0, InetSocketAddress(destination, AODV_PORT));
}

void
RoutingProtocol::ScheduleRreqRetry(Ipv4Address dst)
{
    NS_LOG_FUNCTION(this << dst);
    if (m_addressReqTimer.find(dst) == m_addressReqTimer.end())
    {
        Timer timer(Timer::CANCEL_ON_DESTROY);
        m_addressReqTimer[dst] = timer;
    }
    m_addressReqTimer[dst].SetFunction(&RoutingProtocol::RouteRequestTimerExpire, this);
    m_addressReqTimer[dst].Cancel();
    m_addressReqTimer[dst].SetArguments(dst);
    RoutingTableEntry rt;
    m_routingTable.LookupRoute(dst, rt);
    Time retry;
    if (rt.GetHop() < m_netDiameter)
    {
        retry = 2 * m_nodeTraversalTime * (rt.GetHop() + m_timeoutBuffer);
    }
    else
    {
        NS_ABORT_MSG_UNLESS(rt.GetRreqCnt() > 0, "Unexpected value for GetRreqCount ()");
        uint16_t backoffFactor = rt.GetRreqCnt() - 1;
        NS_LOG_LOGIC("Applying binary exponential backoff factor " << backoffFactor);
        retry = m_netTraversalTime * (1 << backoffFactor);
    }
    m_addressReqTimer[dst].Schedule(retry);
    NS_LOG_LOGIC("Scheduled RREQ retry in " << retry.As(Time::S));
}

void
RoutingProtocol::RecvAodv(Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << socket);
    Address sourceAddress;
    Ptr<Packet> packet = socket->RecvFrom(sourceAddress);
    InetSocketAddress inetSourceAddr = InetSocketAddress::ConvertFrom(sourceAddress);
    Ipv4Address sender = inetSourceAddr.GetIpv4();
    Ipv4Address receiver;

    if (m_socketAddresses.find(socket) != m_socketAddresses.end())
    {
        receiver = m_socketAddresses[socket].GetLocal();
    }
    else if (m_socketSubnetBroadcastAddresses.find(socket) !=
             m_socketSubnetBroadcastAddresses.end())
    {
        receiver = m_socketSubnetBroadcastAddresses[socket].GetLocal();
    }
    else
    {
        NS_ASSERT_MSG(false, "Received a packet from an unknown socket");
    }
    NS_LOG_DEBUG("AODV node " << this << " received a AODV packet from " << sender << " to "
                              << receiver);

    UpdateRouteToNeighbor(sender, receiver);
    TypeHeader tHeader(AODVTYPE_RREQ);
    packet->RemoveHeader(tHeader);
    if (!tHeader.IsValid())
    {
        NS_LOG_DEBUG("AODV message " << packet->GetUid() << " with unknown type received: "
                                     << tHeader.Get() << ". Drop");
        return; // drop
    }
    switch (tHeader.Get())
    {
    case AODVTYPE_RREQ: {
        RecvRequest(packet, receiver, sender);
        break;
    }
    case AODVTYPE_RREP: {
        RecvReply(packet, receiver, sender);
        break;
    }
    case AODVTYPE_RERR: {
        RecvError(packet, sender);
        break;
    }
    case AODVTYPE_RWARN: {
        RecvWarning(packet, sender);
        break;
    }
    case AODVTYPE_RREP_ACK: {
        RecvReplyAck(sender);
        break;
    }
    }
}

bool
RoutingProtocol::UpdateRouteLifeTime(Ipv4Address addr, Time lifetime)
{
    NS_LOG_FUNCTION(this << addr << lifetime);
    RoutingTableEntry rt;
    if (m_routingTable.LookupValidRoute(addr, rt) && !rt.GetPaths().empty())
    {
        rt.SetRreqCnt(0);
        rt.RefreshPath(rt.GetNextHop(), lifetime);
        m_routingTable.Update(rt);
        return true;
    }
    return false;
}

void
RoutingProtocol::UpdateRouteToNeighbor(Ipv4Address sender, Ipv4Address receiver)
{
    NS_LOG_FUNCTION(this << "sender " << sender << " receiver " << receiver);
    InstallNeighbor(sender, receiver, m_activeRouteTimeout, false, 0);
}

void
RoutingProtocol::RecvRequest(Ptr<Packet> p, Ipv4Address receiver, Ipv4Address src)
{
    NS_LOG_FUNCTION(this);
    RreqHeader rreqHeader;
    p->RemoveHeader(rreqHeader);
    Ipv4Address origin = rreqHeader.GetOrigin();
    Ipv4Address dst = rreqHeader.GetDst();
    uint32_t id = rreqHeader.GetId();

    double minLlt = m_lMax;
    if (rreqHeader.HasExtension())
    {
        LearnKinematics(src, rreqHeader.GetExtension());
        minLlt = rreqHeader.GetExtension().minLlt;
    }
    if (IsMyOwnAddress(origin))
    {
        return;
    }
    m_nb.Update(src, Time(m_allowedHelloLoss * m_helloInterval));

    // A proactive request looks for a route that lasts: copies over ending links do not count
    if (rreqHeader.IsProactive() && !IsLinkAdmitted(src))
    {
        return;
    }

    // Every copy of the RREQ may contribute a reverse path; only the first one is processed further
    bool first = !m_rreqIdCache.IsDuplicate(origin, id);
    uint16_t advHop = rreqHeader.GetHopCount();
    uint16_t hop = advHop + 1;
    PathUpdate update =
        OfferRoute(origin,
                   rreqHeader.GetOriginSeqno(),
                   advHop,
                   src,
                   rreqHeader.GetLastHop(),
                   receiver,
                   Time(2 * m_netTraversalTime - 2 * hop * m_nodeTraversalTime),
                   minLlt);
    Ipv4InterfaceAddress iface = m_ipv4->GetAddress(m_ipv4->GetInterfaceForAddress(receiver), 0);

    //  (i) this node is the destination: answer each copy that yields a new disjoint reverse path
    if (IsMyOwnAddress(dst))
    {
        RequestRecord& rec = GetRequestRecord(origin, id);
        if (first)
        {
            // one new sequence number per request, shared by all replies to it
            if (!rreqHeader.GetUnknownSeqno() &&
                int32_t(rreqHeader.GetDstSeqno()) - int32_t(m_seqNo) > 0)
            {
                m_seqNo = rreqHeader.GetDstSeqno();
            }
            m_seqNo++;
            rec.replySeq = m_seqNo;
        }
        if (update != PATH_REJECTED && rec.replies < m_maxPaths)
        {
            rec.replies++;
            SendReply(rreqHeader, src, iface);
        }
        RouteBecameValid(origin);
        return;
    }
    if (update != PATH_REJECTED)
    {
        RouteBecameValid(origin);
    }
    if (!first)
    {
        return;
    }
    RoutingTableEntry toOrigin;
    if (!m_routingTable.LookupValidRoute(origin, toOrigin) ||
        toOrigin.GetSeqNo() != rreqHeader.GetOriginSeqno())
    {
        return; // outdated request
    }
    // Reverse path that is advertised to the neighbours: through src, or the shortest one if the
    // path through src was not accepted
    const PathEntry* revPtr = toOrigin.FindPath(src);
    if (!revPtr)
    {
        revPtr = toOrigin.FindPath(toOrigin.GetNextHop());
    }
    if (!revPtr)
    {
        return;
    }
    const PathEntry rev = *revPtr;

    // (ii) this node has a fresh enough route
    RoutingTableEntry toDst;
    if (m_routingTable.LookupRoute(dst, toDst) && toDst.GetValidSeqNo() &&
        (rreqHeader.GetUnknownSeqno() ||
         int32_t(toDst.GetSeqNo()) - int32_t(rreqHeader.GetDstSeqno()) >= 0))
    {
        if (!rreqHeader.GetDestinationOnly() && toDst.GetFlag() == VALID &&
            SendReplyByIntermediateNode(rreqHeader, rev.nextHop, iface))
        {
            return;
        }
        rreqHeader.SetDstSeqno(toDst.GetSeqNo());
        rreqHeader.SetUnknownSeqno(false);
    }

    SocketIpTtlTag tag;
    p->RemovePacketTag(tag);
    if (tag.GetTtl() < 2)
    {
        NS_LOG_DEBUG("TTL exceeded. Drop RREQ origin " << src << " destination " << dst);
        return;
    }

    rreqHeader.SetHopCount(toOrigin.Advertise());
    m_routingTable.Update(toOrigin);
    rreqHeader.SetLastHop(rev.lastHop); // equals this node if the originator is a neighbour
    if (UsesLlt())
    {
        rreqHeader.SetExtension(MakeExtension(PathLifetime(rev)));
    }

    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag ttl;
        ttl.SetTtl(tag.GetTtl() - 1);
        packet->AddPacketTag(ttl);
        packet->AddHeader(rreqHeader);
        packet->AddHeader(TypeHeader(AODVTYPE_RREQ));
        // Send to all-hosts broadcast if on /32 addr, subnet-directed otherwise
        Ipv4Address destination = j->second.GetMask() == Ipv4Mask::GetOnes()
                                      ? Ipv4Address("255.255.255.255")
                                      : j->second.GetBroadcast();
        m_lastBcastTime = Simulator::Now();
        Simulator::Schedule(Time(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10))),
                            &RoutingProtocol::SendTo,
                            this,
                            j->first,
                            packet,
                            destination);
    }
}

void
RoutingProtocol::TransmitReply(RrepHeader hdr, Ipv4Address nextHop, Ipv4InterfaceAddress iface)
{
    Ptr<Packet> packet = Create<Packet>();
    SocketIpTtlTag tag;
    tag.SetTtl(1); // RREPs are relayed hop by hop by the routing daemon
    packet->AddPacketTag(tag);
    packet->AddHeader(hdr);
    packet->AddHeader(TypeHeader(AODVTYPE_RREP));
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(iface);
    NS_ASSERT(socket);
    socket->SendTo(packet, 0, InetSocketAddress(nextHop, AODV_PORT));
}

void
RoutingProtocol::SendReply(const RreqHeader& rreqHeader,
                           Ipv4Address nextHop,
                           Ipv4InterfaceAddress iface)
{
    NS_LOG_FUNCTION(this << nextHop);
    RrepHeader rrep(/*prefixSize=*/0,
                    /*hopCount=*/0,
                    /*dst=*/rreqHeader.GetDst(),
                    /*dstSeqNo=*/GetRequestRecord(rreqHeader.GetOrigin(), rreqHeader.GetId()).replySeq,
                    /*origin=*/rreqHeader.GetOrigin(),
                    /*lifetime=*/m_myRouteTimeout);
    rrep.SetRequestId(rreqHeader.GetId());
    if (UsesLlt())
    {
        rrep.SetExtension(MakeExtension(m_lMax));
    }
    TransmitReply(rrep, nextHop, iface);
}

bool
RoutingProtocol::SendReplyByIntermediateNode(const RreqHeader& rreqHeader,
                                             Ipv4Address nextHop,
                                             Ipv4InterfaceAddress iface)
{
    NS_LOG_FUNCTION(this);
    RoutingTableEntry toDst;
    m_routingTable.LookupRoute(rreqHeader.GetDst(), toDst);
    int sel = SelectPath(toDst, nextHop, false);
    if (sel < 0)
    {
        return false; // the only path leads back to the requesting neighbour
    }
    PathEntry path = toDst.GetPaths()[sel];
    // A link to a neighbour is maintained by HELLOs, its short table lifetime says nothing about how
    // long the path is usable: alternatives would expire before they are ever needed.
    Time lifetime = path.nextHop == rreqHeader.GetDst()
                        ? m_myRouteTimeout
                        : std::max(m_activeRouteTimeout, Time(path.expire - Simulator::Now()));
    RrepHeader rrep(/*prefixSize=*/0,
                    /*hopCount=*/toDst.Advertise(),
                    /*dst=*/rreqHeader.GetDst(),
                    /*dstSeqNo=*/toDst.GetSeqNo(),
                    /*origin=*/rreqHeader.GetOrigin(),
                    /*lifetime=*/lifetime);
    rrep.SetLastHop(path.lastHop);
    rrep.SetRequestId(rreqHeader.GetId());
    if (UsesLlt())
    {
        rrep.SetExtension(MakeExtension(PathLifetime(path)));
    }
    toDst.InsertPrecursor(nextHop);
    m_routingTable.Update(toDst);
    TransmitReply(rrep, nextHop, iface);
    return true;
}

void
RoutingProtocol::SendReplyAck(Ipv4Address neighbor)
{
    NS_LOG_FUNCTION(this << " to " << neighbor);
    RrepAckHeader h;
    TypeHeader typeHeader(AODVTYPE_RREP_ACK);
    Ptr<Packet> packet = Create<Packet>();
    SocketIpTtlTag tag;
    tag.SetTtl(1);
    packet->AddPacketTag(tag);
    packet->AddHeader(h);
    packet->AddHeader(typeHeader);
    RoutingTableEntry toNeighbor;
    m_routingTable.LookupRoute(neighbor, toNeighbor);
    Ptr<Socket> socket = FindSocketWithInterfaceAddress(toNeighbor.GetInterface());
    NS_ASSERT(socket);
    socket->SendTo(packet, 0, InetSocketAddress(neighbor, AODV_PORT));
}

void
RoutingProtocol::RecvReply(Ptr<Packet> p, Ipv4Address receiver, Ipv4Address sender)
{
    NS_LOG_FUNCTION(this << " src " << sender);
    RrepHeader rrep;
    p->RemoveHeader(rrep);
    Ipv4Address dst = rrep.GetDst();
    Ipv4Address origin = rrep.GetOrigin();
    double minLlt = m_lMax;
    if (rrep.HasExtension())
    {
        LearnKinematics(sender, rrep.GetExtension());
        minLlt = rrep.GetExtension().minLlt;
    }

    // If RREP is Hello message
    if (dst == origin)
    {
        ProcessHello(rrep, receiver);
        return;
    }
    if (IsMyOwnAddress(dst))
    {
        return;
    }

    uint16_t advHop = rrep.GetHopCount();
    PathUpdate update = OfferRoute(dst,
                                   rrep.GetDstSeqno(),
                                   advHop,
                                   sender,
                                   rrep.GetLastHop(),
                                   receiver,
                                   rrep.GetLifeTime(),
                                   minLlt);
    if (update == PATH_REJECTED)
    {
        return;
    }
    if (IsMyOwnAddress(origin))
    {
        RouteBecameValid(dst);
        return;
    }
    RouteBecameValid(dst);

    // Relay the reply over a reverse path that no earlier reply to this request has used
    RoutingTableEntry toOrigin;
    if (!m_routingTable.LookupValidRoute(origin, toOrigin))
    {
        return;
    }
    RequestRecord& rec = GetRequestRecord(origin, rrep.GetRequestId());
    const PathEntry* rev = nullptr;
    for (const auto& q : toOrigin.GetPaths())
    {
        bool used = std::find(rec.usedRev.begin(), rec.usedRev.end(), q.nextHop) != rec.usedRev.end();
        if (!used && q.nextHop != sender && (!rev || q.hopCount < rev->hopCount))
        {
            rev = &q;
        }
    }
    if (!rev)
    {
        return;
    }
    Ipv4Address revHop = rev->nextHop;
    rec.usedRev.push_back(revHop);

    RoutingTableEntry toDst;
    if (!m_routingTable.LookupValidRoute(dst, toDst))
    {
        return;
    }
    const PathEntry* fwd = toDst.FindPath(sender);
    if (!fwd)
    {
        return;
    }
    rrep.SetLastHop(fwd->lastHop);
    if (UsesLlt())
    {
        rrep.SetExtension(MakeExtension(PathLifetime(*fwd)));
    }
    rrep.SetHopCount(toDst.Advertise());
    toDst.InsertPrecursor(revHop);
    m_routingTable.Update(toDst);

    toOrigin.InsertPrecursor(sender);
    toOrigin.RefreshPath(revHop, m_activeRouteTimeout);
    m_routingTable.Update(toOrigin);

    TransmitReply(rrep, revHop, toOrigin.GetInterface());
}

void
RoutingProtocol::RecvReplyAck(Ipv4Address neighbor)
{
    NS_LOG_FUNCTION(this); // RREP-ACK is not used by this implementation
}

void
RoutingProtocol::ProcessHello(const RrepHeader& rrepHeader, Ipv4Address receiver)
{
    NS_LOG_FUNCTION(this << "from " << rrepHeader.GetDst());
    Time lifetime = Time(m_allowedHelloLoss * m_helloInterval);
    InstallNeighbor(rrepHeader.GetDst(), receiver, lifetime, true, rrepHeader.GetDstSeqno());
    if (m_enableHello)
    {
        m_nb.Update(rrepHeader.GetDst(), lifetime);
    }
}

void
RoutingProtocol::RecvError(Ptr<Packet> p, Ipv4Address src)
{
    NS_LOG_FUNCTION(this << " from " << src);
    RerrHeader rerrHeader;
    p->RemoveHeader(rerrHeader);
    std::map<Ipv4Address, uint32_t> reported;
    std::pair<Ipv4Address, uint32_t> un;
    while (rerrHeader.RemoveUnDestination(un))
    {
        if (un.first != src)
        {
            reported.insert(un);
        }
    }
    DropPathsAndReport(src, reported);
}

void
RoutingProtocol::DropPathsAndReport(Ipv4Address nextHop,
                                    const std::map<Ipv4Address, uint32_t>& reported)
{
    std::vector<Ipv4Address> precursors;
    RerrHeader rerrHeader;
    auto flush = [&]() {
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(1);
        packet->AddPacketTag(tag);
        packet->AddHeader(rerrHeader);
        packet->AddHeader(TypeHeader(AODVTYPE_RERR));
        SendRerrMessage(packet, precursors);
        rerrHeader.Clear();
    };
    for (const auto& [dst, reportedSeq] : reported)
    {
        RoutingTableEntry before;
        if (!m_routingTable.LookupValidRoute(dst, before))
        {
            continue;
        }
        uint32_t seq = 0;
        if (!m_routingTable.RemovePath(dst, nextHop, reportedSeq, seq))
        {
            continue; // not affected, or another path is still available
        }
        std::vector<Ipv4Address> prec;
        before.GetPrecursors(prec);
        if (prec.empty())
        {
            continue;
        }
        before.GetPrecursors(precursors);
        if (!rerrHeader.AddUnDestination(dst, seq))
        {
            flush();
            rerrHeader.AddUnDestination(dst, seq);
        }
    }
    if (rerrHeader.GetDestCount() != 0)
    {
        flush();
    }
}

void
RoutingProtocol::RouteRequestTimerExpire(Ipv4Address dst)
{
    NS_LOG_LOGIC(this);
    RoutingTableEntry toDst;
    if (m_routingTable.LookupValidRoute(dst, toDst))
    {
        SendPacketFromQueue(dst);
        NS_LOG_LOGIC("route to " << dst << " found");
        return;
    }
    /*
     *  If a route discovery has been attempted RreqRetries times at the maximum TTL without
     *  receiving any RREP, all data packets destined for the corresponding destination SHOULD be
     *  dropped from the buffer and a Destination Unreachable message SHOULD be delivered to the
     * application.
     */
    if (toDst.GetRreqCnt() == m_rreqRetries)
    {
        NS_LOG_LOGIC("route discovery to " << dst << " has been attempted RreqRetries ("
                                           << m_rreqRetries << ") times with ttl "
                                           << m_netDiameter);
        m_addressReqTimer.erase(dst);
        m_routingTable.DeleteRoute(dst);
        NS_LOG_DEBUG("Route not found. Drop all packets with dst " << dst);
        m_queue.DropPacketWithDst(dst);
        return;
    }

    if (toDst.GetFlag() == IN_SEARCH)
    {
        NS_LOG_LOGIC("Resend RREQ to " << dst << " previous ttl " << toDst.GetHop());
        SendRequest(dst);
    }
    else
    {
        NS_LOG_DEBUG("Route down. Stop search. Drop packet with destination " << dst);
        m_addressReqTimer.erase(dst);
        m_routingTable.DeleteRoute(dst);
        m_queue.DropPacketWithDst(dst);
    }
}

void
RoutingProtocol::HelloTimerExpire()
{
    NS_LOG_FUNCTION(this);
    Time offset = Time(Seconds(0));
    if (m_lastBcastTime > Time(Seconds(0)))
    {
        offset = Simulator::Now() - m_lastBcastTime;
        NS_LOG_DEBUG("Hello deferred due to last bcast at:" << m_lastBcastTime);
    }
    else
    {
        SendHello();
    }
    m_htimer.Cancel();
    Time diff = m_helloInterval - offset;
    m_htimer.Schedule(std::max(Time(Seconds(0)), diff));
    m_lastBcastTime = Time(Seconds(0));
}

void
RoutingProtocol::RreqRateLimitTimerExpire()
{
    NS_LOG_FUNCTION(this);
    m_rreqCount = 0;
    m_rreqRateLimitTimer.Schedule(Seconds(1));
}

void
RoutingProtocol::RerrRateLimitTimerExpire()
{
    NS_LOG_FUNCTION(this);
    m_rerrCount = 0;
    m_rerrRateLimitTimer.Schedule(Seconds(1));
}

void
RoutingProtocol::AckTimerExpire(Ipv4Address neighbor, Time blacklistTimeout)
{
    NS_LOG_FUNCTION(this);
    m_routingTable.MarkLinkAsUnidirectional(neighbor, blacklistTimeout);
}

void
RoutingProtocol::SendHello()
{
    NS_LOG_FUNCTION(this);
    /* Broadcast a RREP with TTL = 1 with the RREP message fields set as follows:
     *   Destination IP Address         The node's IP address.
     *   Destination Sequence Number    The node's latest sequence number.
     *   Hop Count                      0
     *   Lifetime                       AllowedHelloLoss * HelloInterval
     */
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;
        RrepHeader helloHeader(/*prefixSize=*/0,
                               /*hopCount=*/0,
                               /*dst=*/iface.GetLocal(),
                               /*dstSeqNo=*/m_seqNo,
                               /*origin=*/iface.GetLocal(),
                               /*lifetime=*/Time(m_allowedHelloLoss * m_helloInterval));
        if (UsesLlt())
        {
            helloHeader.SetExtension(MakeExtension(m_lMax));
        }
        Ptr<Packet> packet = Create<Packet>();
        SocketIpTtlTag tag;
        tag.SetTtl(1);
        packet->AddPacketTag(tag);
        packet->AddHeader(helloHeader);
        TypeHeader tHeader(AODVTYPE_RREP);
        packet->AddHeader(tHeader);
        // Send to all-hosts broadcast if on /32 addr, subnet-directed otherwise
        Ipv4Address destination;
        if (iface.GetMask() == Ipv4Mask::GetOnes())
        {
            destination = Ipv4Address("255.255.255.255");
        }
        else
        {
            destination = iface.GetBroadcast();
        }
        Time jitter = Time(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10)));
        Simulator::Schedule(jitter, &RoutingProtocol::SendTo, this, socket, packet, destination);
    }
}

void
RoutingProtocol::SendPacketFromQueue(Ipv4Address dst)
{
    NS_LOG_FUNCTION(this);
    QueueEntry queueEntry;
    RoutingTableEntry rt;
    while (m_routingTable.LookupValidRoute(dst, rt) && m_queue.Dequeue(dst, queueEntry))
    {
        int sel = SelectPath(rt, Ipv4Address(), true);
        NS_ASSERT(sel >= 0);
        Ipv4Address nextHop = rt.GetPaths()[sel].nextHop;
        Ptr<Ipv4Route> route = MakeRoute(rt, nextHop);
        RefreshPath(dst, nextHop);
        DeferredRouteOutputTag tag;
        Ptr<Packet> p = ConstCast<Packet>(queueEntry.GetPacket());
        if (p->RemovePacketTag(tag) && tag.GetInterface() != -1 &&
            tag.GetInterface() != m_ipv4->GetInterfaceForDevice(route->GetOutputDevice()))
        {
            NS_LOG_DEBUG("Output device doesn't match. Dropped.");
            return;
        }
        UnicastForwardCallback ucb = queueEntry.GetUnicastForwardCallback();
        Ipv4Header header = queueEntry.GetIpv4Header();
        header.SetSource(route->GetSource());
        header.SetTtl(header.GetTtl() +
                      1); // compensate extra TTL decrement by fake loopback routing
        ucb(route, p, header);
    }
}

void
RoutingProtocol::SendRerrWhenBreaksLinkToNextHop(Ipv4Address nextHop)
{
    NS_LOG_FUNCTION(this << nextHop);
    std::map<Ipv4Address, uint32_t> affected;
    m_routingTable.GetListOfDestinationWithNextHop(nextHop, affected);
    for (auto& a : affected)
    {
        a.second = 0; // no sequence number was reported by another node
    }
    m_kinematics.erase(nextHop);
    DropPathsAndReport(nextHop, affected);
}

void
RoutingProtocol::SendRerrWhenNoRouteToForward(Ipv4Address dst,
                                              uint32_t dstSeqNo,
                                              Ipv4Address origin)
{
    NS_LOG_FUNCTION(this);
    // A node SHOULD NOT originate more than RERR_RATELIMIT RERR messages per second.
    if (m_rerrCount == m_rerrRateLimit)
    {
        // Just make sure that the RerrRateLimit timer is running and will expire
        NS_ASSERT(m_rerrRateLimitTimer.IsRunning());
        // discard the packet and return
        NS_LOG_LOGIC("RerrRateLimit reached at "
                     << Simulator::Now().As(Time::S) << " with timer delay left "
                     << m_rerrRateLimitTimer.GetDelayLeft().As(Time::S) << "; suppressing RERR");
        return;
    }
    m_rerrCount++;
    RerrHeader rerrHeader;
    rerrHeader.AddUnDestination(dst, dstSeqNo);
    Ptr<Packet> packet = Create<Packet>();
    SocketIpTtlTag tag;
    tag.SetTtl(1);
    packet->AddPacketTag(tag);
    packet->AddHeader(rerrHeader);
    packet->AddHeader(TypeHeader(AODVTYPE_RERR));
    // With several paths the previous hop of the packet is not necessarily the next hop of the
    // reverse route, so the error is broadcast: every neighbour that uses this node for dst reacts.
    for (auto i = m_socketAddresses.begin(); i != m_socketAddresses.end(); ++i)
    {
        Ipv4Address destination = i->second.GetMask() == Ipv4Mask::GetOnes()
                                      ? Ipv4Address("255.255.255.255")
                                      : i->second.GetBroadcast();
        i->first->SendTo(packet->Copy(), 0, InetSocketAddress(destination, AODV_PORT));
    }
}

void
RoutingProtocol::SendRerrMessage(Ptr<Packet> packet, std::vector<Ipv4Address> precursors)
{
    NS_LOG_FUNCTION(this);

    if (precursors.empty())
    {
        NS_LOG_LOGIC("No precursors");
        return;
    }
    // A node SHOULD NOT originate more than RERR_RATELIMIT RERR messages per second.
    if (m_rerrCount == m_rerrRateLimit)
    {
        // Just make sure that the RerrRateLimit timer is running and will expire
        NS_ASSERT(m_rerrRateLimitTimer.IsRunning());
        // discard the packet and return
        NS_LOG_LOGIC("RerrRateLimit reached at "
                     << Simulator::Now().As(Time::S) << " with timer delay left "
                     << m_rerrRateLimitTimer.GetDelayLeft().As(Time::S) << "; suppressing RERR");
        return;
    }
    // If there is only one precursor, RERR SHOULD be unicast toward that precursor
    if (precursors.size() == 1)
    {
        RoutingTableEntry toPrecursor;
        if (m_routingTable.LookupValidRoute(precursors.front(), toPrecursor))
        {
            Ptr<Socket> socket = FindSocketWithInterfaceAddress(toPrecursor.GetInterface());
            NS_ASSERT(socket);
            NS_LOG_LOGIC("one precursor => unicast RERR to "
                         << toPrecursor.GetDestination() << " from "
                         << toPrecursor.GetInterface().GetLocal());
            Simulator::Schedule(Time(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10))),
                                &RoutingProtocol::SendTo,
                                this,
                                socket,
                                packet,
                                precursors.front());
            m_rerrCount++;
        }
        return;
    }

    m_rerrCount++;
    //  Should only transmit RERR on those interfaces which have precursor nodes for the broken
    //  route
    std::vector<Ipv4InterfaceAddress> ifaces;
    RoutingTableEntry toPrecursor;
    for (auto i = precursors.begin(); i != precursors.end(); ++i)
    {
        if (m_routingTable.LookupValidRoute(*i, toPrecursor) &&
            std::find(ifaces.begin(), ifaces.end(), toPrecursor.GetInterface()) == ifaces.end())
        {
            ifaces.push_back(toPrecursor.GetInterface());
        }
    }

    for (auto i = ifaces.begin(); i != ifaces.end(); ++i)
    {
        Ptr<Socket> socket = FindSocketWithInterfaceAddress(*i);
        NS_ASSERT(socket);
        NS_LOG_LOGIC("Broadcast RERR message from interface " << i->GetLocal());
        // std::cout << "Broadcast RERR message from interface " << i->GetLocal () << std::endl;
        // Send to all-hosts broadcast if on /32 addr, subnet-directed otherwise
        Ptr<Packet> p = packet->Copy();
        Ipv4Address destination;
        if (i->GetMask() == Ipv4Mask::GetOnes())
        {
            destination = Ipv4Address("255.255.255.255");
        }
        else
        {
            destination = i->GetBroadcast();
        }
        Simulator::Schedule(Time(MilliSeconds(m_uniformRandomVariable->GetInteger(0, 10))),
                            &RoutingProtocol::SendTo,
                            this,
                            socket,
                            p,
                            destination);
    }
}

Ptr<Socket>
RoutingProtocol::FindSocketWithInterfaceAddress(Ipv4InterfaceAddress addr) const
{
    NS_LOG_FUNCTION(this << addr);
    for (auto j = m_socketAddresses.begin(); j != m_socketAddresses.end(); ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;
        if (iface == addr)
        {
            return socket;
        }
    }
    Ptr<Socket> socket;
    return socket;
}

Ptr<Socket>
RoutingProtocol::FindSubnetBroadcastSocketWithInterfaceAddress(Ipv4InterfaceAddress addr) const
{
    NS_LOG_FUNCTION(this << addr);
    for (auto j = m_socketSubnetBroadcastAddresses.begin();
         j != m_socketSubnetBroadcastAddresses.end();
         ++j)
    {
        Ptr<Socket> socket = j->first;
        Ipv4InterfaceAddress iface = j->second;
        if (iface == addr)
        {
            return socket;
        }
    }
    Ptr<Socket> socket;
    return socket;
}

void
RoutingProtocol::DoInitialize()
{
    NS_LOG_FUNCTION(this);
    uint32_t startTime;
    if (m_enableHello)
    {
        m_htimer.SetFunction(&RoutingProtocol::HelloTimerExpire, this);
        startTime = m_uniformRandomVariable->GetInteger(0, 100);
        NS_LOG_DEBUG("Starting at time " << startTime << "ms");
        m_htimer.Schedule(MilliSeconds(startTime));
    }
    Ipv4RoutingProtocol::DoInitialize();
}

} // namespace aomdvmp
} // namespace ns3
