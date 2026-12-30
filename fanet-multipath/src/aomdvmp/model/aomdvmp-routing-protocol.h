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
#ifndef AOMDVMPROUTINGPROTOCOL_H
#define AOMDVMPROUTINGPROTOCOL_H

#include "aomdvmp-dpd.h"
#include "aomdvmp-neighbor.h"
#include "aomdvmp-packet.h"
#include "aomdvmp-rqueue.h"
#include "aomdvmp-rtable.h"

#include "ns3/ipv4-interface.h"
#include "ns3/ipv4-l3-protocol.h"
#include "ns3/ipv4-routing-protocol.h"
#include "ns3/mac48-address.h"
#include "ns3/wifi-phy.h"
#include "ns3/node.h"
#include "ns3/output-stream-wrapper.h"
#include "ns3/random-variable-stream.h"

#include <map>

namespace ns3
{

class WifiMpdu;
enum WifiMacDropReason : uint8_t; // opaque enum declaration

namespace aomdvmp
{
/**
 * \ingroup aomdvmp
 *
 * \brief Path selection rule applied to every data packet
 */
enum SelectionMode
{
    SEL_MINHOP = 0, //!< shortest path (standard AOMDV)
    SEL_MAXLLT = 1, //!< path with the largest residual link lifetime, deterministic
    SEL_RANDOM = 2, //!< uniform random path
    SEL_PFM = 3,    //!< roulette wheel weighted by the probabilistic freshness metric (PM-AOMDV)
    SEL_PREDICTIVE = 4, //!< shortest path among those that outlive the warning time
    SEL_SIGNAL = 5,     //!< as SEL_PREDICTIVE, but a link is ending when its received power is low
};

/// Counters describing how often a selection decision existed at all
struct SelectionStats
{
    uint64_t decisions{0};    //!< forwarding decisions towards a destination that is not a neighbour
    uint64_t multi{0};        //!< decisions with at least two valid paths
    uint64_t pathSum{0};      //!< sum of the number of valid paths over all decisions
    uint64_t notShortest{0};  //!< decisions that chose a path longer than the shortest one
    uint64_t notFreshest{0};  //!< decisions that did not choose the largest-LLT path (LLT modes)
    uint64_t salvaged{0};     //!< packets re-sent over an alternative path after a link failure
    uint64_t rreqOriginated{0}; //!< RREQs originated (route discoveries incl. ring search steps)
    uint64_t proactiveRreq{0};  //!< proactive discoveries started
    uint64_t warnings{0};       //!< early warnings originated by relays
    uint64_t switched{0};       //!< predictive mode: shortest path avoided because it is ending
    double lltSum{0};         //!< sum of LLT/l_max of the chosen path over multi decisions
};

/**
 * \ingroup aomdvmp
 * \brief AOMDV routing protocol with selectable path selection rule
 */
class RoutingProtocol : public Ipv4RoutingProtocol
{
  public:
    /**
     * \brief Get the type ID.
     * \return the object TypeId
     */
    static TypeId GetTypeId();
    static const uint32_t AODV_PORT;

    /// constructor
    RoutingProtocol();
    ~RoutingProtocol() override;
    void DoDispose() override;

    // Inherited from Ipv4RoutingProtocol
    Ptr<Ipv4Route> RouteOutput(Ptr<Packet> p,
                               const Ipv4Header& header,
                               Ptr<NetDevice> oif,
                               Socket::SocketErrno& sockerr) override;
    bool RouteInput(Ptr<const Packet> p,
                    const Ipv4Header& header,
                    Ptr<const NetDevice> idev,
                    const UnicastForwardCallback& ucb,
                    const MulticastForwardCallback& mcb,
                    const LocalDeliverCallback& lcb,
                    const ErrorCallback& ecb) override;
    void NotifyInterfaceUp(uint32_t interface) override;
    void NotifyInterfaceDown(uint32_t interface) override;
    void NotifyAddAddress(uint32_t interface, Ipv4InterfaceAddress address) override;
    void NotifyRemoveAddress(uint32_t interface, Ipv4InterfaceAddress address) override;
    void SetIpv4(Ptr<Ipv4> ipv4) override;
    void PrintRoutingTable(Ptr<OutputStreamWrapper> stream,
                           Time::Unit unit = Time::S) const override;

    // Handle protocol parameters
    /**
     * Get maximum queue time
     * \returns the maximum queue time
     */
    Time GetMaxQueueTime() const
    {
        return m_maxQueueTime;
    }

    /**
     * Set the maximum queue time
     * \param t the maximum queue time
     */
    void SetMaxQueueTime(Time t);

    /**
     * Get the maximum queue length
     * \returns the maximum queue length
     */
    uint32_t GetMaxQueueLen() const
    {
        return m_maxQueueLen;
    }

    /**
     * Set the maximum queue length
     * \param len the maximum queue length
     */
    void SetMaxQueueLen(uint32_t len);

    /**
     * Get destination only flag
     * \returns the destination only flag
     */
    bool GetDestinationOnlyFlag() const
    {
        return m_destinationOnly;
    }

    /**
     * Set destination only flag
     * \param f the destination only flag
     */
    void SetDestinationOnlyFlag(bool f)
    {
        m_destinationOnly = f;
    }

    /**
     * Get gratuitous reply flag
     * \returns the gratuitous reply flag
     */
    bool GetGratuitousReplyFlag() const
    {
        return m_gratuitousReply;
    }

    /**
     * Set gratuitous reply flag
     * \param f the gratuitous reply flag
     */
    void SetGratuitousReplyFlag(bool f)
    {
        m_gratuitousReply = f;
    }

    /**
     * Set hello enable
     * \param f the hello enable flag
     */
    void SetHelloEnable(bool f)
    {
        m_enableHello = f;
    }

    /**
     * Get hello enable flag
     * \returns the enable hello flag
     */
    bool GetHelloEnable() const
    {
        return m_enableHello;
    }

    /**
     * Set broadcast enable flag
     * \param f enable broadcast flag
     */
    void SetBroadcastEnable(bool f)
    {
        m_enableBroadcast = f;
    }

    /**
     * Get broadcast enable flag
     * \returns the broadcast enable flag
     */
    bool GetBroadcastEnable() const
    {
        return m_enableBroadcast;
    }

    /**
     * Assign a fixed random variable stream number to the random variables
     * used by this model.  Return the number of streams (possibly zero) that
     * have been assigned.
     *
     * \param stream first stream index to use
     * \return the number of stream indices assigned by this model
     */
    int64_t AssignStreams(int64_t stream);

    /// \return the routing table (for tests)
    const RoutingTable& GetTable() const
    {
        return m_routingTable;
    }

    /// \return selection counters of this node
    const SelectionStats& GetSelectionStats() const
    {
        return m_stats;
    }

  protected:
    void DoInitialize() override;

  private:
    /**
     * Notify that an MPDU was dropped.
     *
     * \param reason the reason why the MPDU was dropped
     * \param mpdu the dropped MPDU
     */
    void NotifyTxError(WifiMacDropReason reason, Ptr<const WifiMpdu> mpdu);

    // Protocol parameters.
    uint32_t m_rreqRetries; ///< Maximum number of retransmissions of RREQ with TTL = NetDiameter to
                            ///< discover a route
    uint16_t m_ttlStart;    ///< Initial TTL value for RREQ.
    uint16_t m_ttlIncrement; ///< TTL increment for each attempt using the expanding ring search for
                             ///< RREQ dissemination.
    uint16_t m_ttlThreshold; ///< Maximum TTL value for expanding ring search, TTL = NetDiameter is
                             ///< used beyond this value.
    uint16_t m_timeoutBuffer;  ///< Provide a buffer for the timeout.
    uint16_t m_rreqRateLimit;  ///< Maximum number of RREQ per second.
    uint16_t m_rerrRateLimit;  ///< Maximum number of REER per second.
    Time m_activeRouteTimeout; ///< Period of time during which the route is considered to be valid.
    uint32_t m_netDiameter; ///< Net diameter measures the maximum possible number of hops between
                            ///< two nodes in the network
    /**
     * NodeTraversalTime is a conservative estimate of the average one hop traversal time for
     * packets and should include queuing delays, interrupt processing times and transfer times.
     */
    Time m_nodeTraversalTime;
    Time m_netTraversalTime;  ///< Estimate of the average net traversal time.
    Time m_pathDiscoveryTime; ///< Estimate of maximum time needed to find route in network.
    Time m_myRouteTimeout;    ///< Value of lifetime field in RREP generating by this node.
    /**
     * Every HelloInterval the node checks whether it has sent a broadcast  within the last
     * HelloInterval. If it has not, it MAY broadcast a  Hello message
     */
    Time m_helloInterval;
    uint32_t m_allowedHelloLoss; ///< Number of hello messages which may be loss for valid link
    /**
     * DeletePeriod is intended to provide an upper bound on the time for which an upstream node A
     * can have a neighbor B as an active next hop for destination D, while B has invalidated the
     * route to D.
     */
    Time m_deletePeriod;
    Time m_nextHopWait;      ///< Period of our waiting for the neighbour's RREP_ACK
    Time m_blackListTimeout; ///< Time for which the node is put into the blacklist
    uint32_t m_maxQueueLen;  ///< The maximum number of packets that we allow a routing protocol to
                             ///< buffer.
    Time m_maxQueueTime;     ///< The maximum period of time that a routing protocol is allowed to
                             ///< buffer a packet for.
    bool m_destinationOnly;  ///< Indicates only the destination may respond to this RREQ.
    bool m_gratuitousReply;  ///< Indicates whether a gratuitous RREP should be unicast to the node
                             ///< originated route discovery.
    bool m_enableHello;      ///< Indicates whether a hello messages enable
    bool m_enableBroadcast;  ///< Indicates whether a a broadcast data packets forwarding enable

    // ---- multipath and path selection ----
    SelectionMode m_selMode; ///< path selection rule
    double m_lambda;         ///< PFM freshness decay
    double m_beta;           ///< PFM hop-count exponent
    double m_lMax;           ///< LLT normalisation constant l_max (s)
    double m_linkRange;      ///< link range R_s used by the LLT predictor (m)
    uint32_t m_maxPaths;     ///< maximum number of paths per destination
    uint16_t m_maxHopDiff;   ///< maximum extra hops of an alternative path
    bool m_enableSalvage;    ///< re-send packets over an alternative path after a link failure
    bool m_enableProactive;  ///< discover a new route before the old one breaks
    bool m_enableWarning;    ///< relays warn the source about links that are about to break
    Time m_warnTime;         ///< a path with less residual lifetime is considered ending
    Time m_minLinkLlt;       ///< proactive RREQs ignore links with less residual lifetime
    Time m_proactiveInterval; ///< minimum time between proactive discoveries / warnings
    double m_positionError;  ///< standard deviation of the reported position per axis (m)
    double m_velocityError;  ///< standard deviation of the reported velocity per axis (m/s)
    Ptr<NormalRandomVariable> m_noise; ///< GPS error
    SelectionStats m_stats;  ///< counters
    std::map<Ipv4Address, Time> m_lastProactive; ///< last proactive discovery per destination
    std::map<std::pair<Ipv4Address, Ipv4Address>, Time> m_lastWarning; ///< per (dst, origin)

    /**
     * Predictive mode, source side: start a discovery if the path in use is ending
     * \param dst destination
     * \param residual predicted residual lifetime of the path in use (s)
     */
    void MaybeDiscoverEarly(Ipv4Address dst, double residual);
    /**
     * Send a RREQ for dst without touching the working route
     * \param dst destination
     * \param hops current route length
     */
    void SendProactiveRequest(Ipv4Address dst, uint16_t hops);
    /**
     * Broadcast a RREQ on all interfaces
     * \param rreqHeader the request without origin
     * \param ttl time to live
     */
    void BroadcastRequest(RreqHeader rreqHeader, uint16_t ttl);
    /**
     * Unicast an early warning one hop towards the source
     * \param dst destination of the path
     * \param origin source of the flow
     * \param residual residual lifetime (s)
     */
    void SendWarning(Ipv4Address dst, Ipv4Address origin, double residual);
    /**
     * \param p the packet
     * \param sender the neighbour
     */
    void RecvWarning(Ptr<Packet> p, Ipv4Address sender);

    /// Last kinematic state reported by a neighbour
    struct Kinematics
    {
        double x, y, z, vx, vy, vz; ///< position (m) and velocity (m/s)
        Time t;                     ///< time of the report
    };

    std::map<Ipv4Address, Kinematics> m_kinematics; ///< neighbours' reported motion

    /// State kept per RREQ (origin, id)
    struct RequestRecord
    {
        Time expire;                      ///< when to forget the record
        uint32_t replySeq;                ///< sequence number used in the replies (destination only)
        uint32_t replies;                 ///< number of replies sent by the destination
        std::vector<Ipv4Address> usedRev; ///< reverse next hops already used to forward a RREP
    };

    std::map<std::pair<Ipv4Address, uint32_t>, RequestRecord> m_requests; ///< RREQ records

    /// \return true if the selection rule needs link lifetimes
    bool UsesLlt() const
    {
        return m_selMode == SEL_MAXLLT || m_selMode == SEL_PFM ||
               m_selMode == SEL_PREDICTIVE;
    }

    /// \return true for the modes with predictive route maintenance
    bool IsPreemptive() const
    {
        return m_selMode == SEL_PREDICTIVE || m_selMode == SEL_SIGNAL;
    }

    /**
     * Admission rule for early requests
     * \param nb the neighbour that transmitted the request
     * \return true if the link to nb may become part of a new route
     */
    bool IsLinkAdmitted(Ipv4Address nb) const;
    /**
     * Wi-Fi monitor trace sink: remember the power received from each neighbour
     * \param packet the frame
     * \param freq channel frequency
     * \param tx transmission parameters
     * \param mpdu A-MPDU information
     * \param sn signal and noise power (dBm)
     * \param staId station id
     */
    void SniffRx(Ptr<const Packet> packet,
                 uint16_t freq,
                 WifiTxVector tx,
                 MpduInfo mpdu,
                 SignalNoiseDbm sn,
                 uint16_t staId);

    /// Received power of a neighbour
    struct Signal
    {
        double last{0};      ///< power of the latest frame (dBm)
        uint32_t weak{0};    ///< number of consecutive frames below the threshold
    };

    std::map<Mac48Address, Signal> m_signal; ///< received power per transmitter
    double m_signalThreshold;                ///< preemptive power threshold (dBm)
    uint32_t m_signalCount;                  ///< consecutive weak frames that mark a link as ending
    /**
     * \param nb the neighbour
     * \return its signal record or nullptr
     */
    const Signal* FindSignal(Ipv4Address nb) const;

    /**
     * \param origin RREQ originator
     * \param id RREQ id
     * \return the record (created if needed)
     */
    RequestRecord& GetRequestRecord(Ipv4Address origin, uint32_t id);
    /**
     * \param minLlt minimum LLT to report
     * \return extension with this node's own position and velocity
     */
    LltExtension MakeExtension(double minLlt) const;
    /**
     * \param nb neighbour
     * \param e the reported motion
     */
    void LearnKinematics(Ipv4Address nb, const LltExtension& e);
    /**
     * Predicted residual lifetime of the link to a neighbour in [0, l_max]
     * \param nb the neighbour
     * \return link lifetime (s)
     */
    double LinkLifetime(Ipv4Address nb) const;
    /**
     * Residual lifetime of a path: minimum over all its links, in [0, l_max]
     * \param p the path
     * \return path lifetime (s)
     */
    double PathLifetime(const PathEntry& p) const;
    /**
     * Apply the selection rule
     * \param rt valid routing entry
     * \param exclude next hop that must not be used (or Ipv4Address())
     * \param count update the counters
     * \return index into rt.GetPaths(), or -1
     */
    int SelectPath(const RoutingTableEntry& rt, Ipv4Address exclude, bool count);
    /**
     * \param rt routing entry
     * \param nextHop the next hop
     * \return a new Ipv4Route through nextHop
     */
    Ptr<Ipv4Route> MakeRoute(const RoutingTableEntry& rt, Ipv4Address nextHop) const;
    /**
     * Send a packet that the MAC gave up on over an alternative path
     * \param packet packet without IP header
     * \param header its IP header
     */
    void Salvage(Ptr<Packet> packet, Ipv4Header header);
    /**
     * Store the direct path to a neighbour
     * \param nb neighbour
     * \param receiver own interface address
     * \param lifetime path lifetime
     * \param seqValid sequence number known
     * \param seqNo sequence number
     */
    void InstallNeighbor(Ipv4Address nb,
                         Ipv4Address receiver,
                         Time lifetime,
                         bool seqValid,
                         uint32_t seqNo);
    /**
     * Offer a multi-hop path to the routing table
     * \param dst destination
     * \param seqNo sequence number
     * \param advHop hop count advertised by the neighbour
     * \param nextHop the neighbour
     * \param lastHop last hop before dst (Ipv4Address() if the neighbour is dst)
     * \param receiver own interface address
     * \param lifetime path lifetime
     * \param minLlt minimum LLT of the links beyond the first one
     * \return result
     */
    PathUpdate OfferRoute(Ipv4Address dst,
                          uint32_t seqNo,
                          uint16_t advHop,
                          Ipv4Address nextHop,
                          Ipv4Address lastHop,
                          Ipv4Address receiver,
                          Time lifetime,
                          double minLlt);
    /**
     * Stop a pending discovery and send buffered packets once a route is valid
     * \param dst destination
     */
    void RouteBecameValid(Ipv4Address dst);
    /**
     * \param dst destination
     * \param nextHop next hop of the path to refresh
     */
    void RefreshPath(Ipv4Address dst, Ipv4Address nextHop);
    /**
     * Unicast a RREP
     */
    void TransmitReply(RrepHeader hdr, Ipv4Address nextHop, Ipv4InterfaceAddress iface);

    /// IP protocol
    Ptr<Ipv4> m_ipv4;
    /// Raw unicast socket per each IP interface, map socket -> iface address (IP + mask)
    std::map<Ptr<Socket>, Ipv4InterfaceAddress> m_socketAddresses;
    /// Raw subnet directed broadcast socket per each IP interface, map socket -> iface address (IP
    /// + mask)
    std::map<Ptr<Socket>, Ipv4InterfaceAddress> m_socketSubnetBroadcastAddresses;
    /// Loopback device used to defer RREQ until packet will be fully formed
    Ptr<NetDevice> m_lo;

    /// Routing table
    RoutingTable m_routingTable;
    /// A "drop-front" queue used by the routing layer to buffer packets to which it does not have a
    /// route.
    RequestQueue m_queue;
    /// Broadcast ID
    uint32_t m_requestId;
    /// Request sequence number
    uint32_t m_seqNo;
    /// Handle duplicated RREQ
    IdCache m_rreqIdCache;
    /// Handle duplicated broadcast/multicast packets
    DuplicatePacketDetection m_dpd;
    /// Handle neighbors
    Neighbors m_nb;
    /// Number of RREQs used for RREQ rate control
    uint16_t m_rreqCount;
    /// Number of RERRs used for RERR rate control
    uint16_t m_rerrCount;

  private:
    /// Start protocol operation
    void Start();
    /**
     * Queue packet and send route request
     *
     * \param p the packet to route
     * \param header the IP header
     * \param ucb the UnicastForwardCallback function
     * \param ecb the ErrorCallback function
     */
    void DeferredRouteOutput(Ptr<const Packet> p,
                             const Ipv4Header& header,
                             UnicastForwardCallback ucb,
                             ErrorCallback ecb);
    /**
     * If route exists and is valid, forward packet.
     *
     * \param p the packet to route
     * \param header the IP header
     * \param ucb the UnicastForwardCallback function
     * \param ecb the ErrorCallback function
     * \returns true if forwarded
     */
    bool Forwarding(Ptr<const Packet> p,
                    const Ipv4Header& header,
                    UnicastForwardCallback ucb,
                    ErrorCallback ecb);
    /**
     * Repeated attempts by a source node at route discovery for a single destination
     * use the expanding ring search technique.
     * \param dst the destination IP address
     */
    void ScheduleRreqRetry(Ipv4Address dst);
    /**
     * Set lifetime field in routing table entry to the maximum of existing lifetime and lt, if the
     * entry exists
     * \param addr destination address
     * \param lt proposed time for lifetime field in routing table entry for destination with
     * address addr.
     * \return true if route to destination address addr exist
     */
    bool UpdateRouteLifeTime(Ipv4Address addr, Time lt);
    /**
     * Update neighbor record.
     * \param receiver is supposed to be my interface
     * \param sender is supposed to be IP address of my neighbor.
     */
    void UpdateRouteToNeighbor(Ipv4Address sender, Ipv4Address receiver);
    /**
     * Test whether the provided address is assigned to an interface on this node
     * \param src the source IP address
     * \returns true if the IP address is the node's IP address
     */
    bool IsMyOwnAddress(Ipv4Address src);
    /**
     * Find unicast socket with local interface address iface
     *
     * \param iface the interface
     * \returns the socket associated with the interface
     */
    Ptr<Socket> FindSocketWithInterfaceAddress(Ipv4InterfaceAddress iface) const;
    /**
     * Find subnet directed broadcast socket with local interface address iface
     *
     * \param iface the interface
     * \returns the socket associated with the interface
     */
    Ptr<Socket> FindSubnetBroadcastSocketWithInterfaceAddress(Ipv4InterfaceAddress iface) const;
    /**
     * Process hello message
     *
     * \param rrepHeader RREP message header
     * \param receiverIfaceAddr receiver interface IP address
     */
    void ProcessHello(const RrepHeader& rrepHeader, Ipv4Address receiverIfaceAddr);
    /**
     * Create loopback route for given header
     *
     * \param header the IP header
     * \param oif the output interface net device
     * \returns the route
     */
    Ptr<Ipv4Route> LoopbackRoute(const Ipv4Header& header, Ptr<NetDevice> oif) const;

    /**
     * \name Receive control packets
     * @{
     */
    /**
     * Receive and process control packet
     * \param socket input socket
     */
    void RecvAodv(Ptr<Socket> socket);
    /**
     * Receive RREQ
     * \param p packet
     * \param receiver receiver address
     * \param src sender address
     */
    void RecvRequest(Ptr<Packet> p, Ipv4Address receiver, Ipv4Address src);
    /**
     * Receive RREP
     * \param p packet
     * \param my destination address
     * \param src sender address
     */
    void RecvReply(Ptr<Packet> p, Ipv4Address my, Ipv4Address src);
    /**
     * Receive RREP_ACK
     * \param neighbor neighbor address
     */
    void RecvReplyAck(Ipv4Address neighbor);
    /**
     * Receive RERR
     * \param p packet
     * \param src sender address
     */
    /// Receive  from node with address src
    void RecvError(Ptr<Packet> p, Ipv4Address src);
    /** @} */

    /**
     * \name Send
     * @{
     */
    /** Forward packet from route request queue
     * \param dst destination address
     */
    void SendPacketFromQueue(Ipv4Address dst);
    /// Send hello
    void SendHello();
    /** Send RREQ
     * \param dst destination address
     */
    void SendRequest(Ipv4Address dst);
    /** Send RREP as the destination
     * \param rreqHeader route request header
     * \param nextHop neighbour that delivered this copy of the RREQ
     * \param iface interface
     */
    void SendReply(const RreqHeader& rreqHeader, Ipv4Address nextHop, Ipv4InterfaceAddress iface);
    /** Send RREP by intermediate node
     * \param rreqHeader route request header
     * \param nextHop neighbour that delivered the RREQ
     * \param iface interface
     * \return true if a reply was sent
     */
    bool SendReplyByIntermediateNode(const RreqHeader& rreqHeader,
                                     Ipv4Address nextHop,
                                     Ipv4InterfaceAddress iface);
    /** Send RREP_ACK
     * \param neighbor neighbor address
     */
    void SendReplyAck(Ipv4Address neighbor);
    /** Initiate RERR
     * \param nextHop next hop address
     */
    void SendRerrWhenBreaksLinkToNextHop(Ipv4Address nextHop);
    /**
     * Remove the paths through nextHop, invalidate destinations without paths and report them
     * \param nextHop the lost or reporting neighbour
     * \param reported destinations to examine with their reported sequence numbers
     */
    void DropPathsAndReport(Ipv4Address nextHop, const std::map<Ipv4Address, uint32_t>& reported);
    /** Forward RERR
     * \param packet packet
     * \param precursors list of addresses of the visited nodes
     */
    void SendRerrMessage(Ptr<Packet> packet, std::vector<Ipv4Address> precursors);
    /**
     * Send RERR message when no route to forward input packet. Unicast if there is reverse route to
     * originating node, broadcast otherwise.
     * \param dst destination node IP address
     * \param dstSeqNo destination node sequence number
     * \param origin originating node IP address
     */
    void SendRerrWhenNoRouteToForward(Ipv4Address dst, uint32_t dstSeqNo, Ipv4Address origin);
    /** @} */

    /**
     * Send packet to destination socket
     * \param socket destination node socket
     * \param packet packet to send
     * \param destination destination node IP address
     */
    void SendTo(Ptr<Socket> socket, Ptr<Packet> packet, Ipv4Address destination);

    /// Hello timer
    Timer m_htimer;
    /// Schedule next send of hello message
    void HelloTimerExpire();
    /// RREQ rate limit timer
    Timer m_rreqRateLimitTimer;
    /// Reset RREQ count and schedule RREQ rate limit timer with delay 1 sec.
    void RreqRateLimitTimerExpire();
    /// RERR rate limit timer
    Timer m_rerrRateLimitTimer;
    /// Reset RERR count and schedule RERR rate limit timer with delay 1 sec.
    void RerrRateLimitTimerExpire();
    /// Map IP address + RREQ timer.
    std::map<Ipv4Address, Timer> m_addressReqTimer;
    /**
     * Handle route discovery process
     * \param dst the destination IP address
     */
    void RouteRequestTimerExpire(Ipv4Address dst);
    /**
     * Mark link to neighbor node as unidirectional for blacklistTimeout
     *
     * \param neighbor the IP address of the neighbor node
     * \param blacklistTimeout the black list timeout time
     */
    void AckTimerExpire(Ipv4Address neighbor, Time blacklistTimeout);

    /// Provides uniform random variables.
    Ptr<UniformRandomVariable> m_uniformRandomVariable;
    /// Keep track of the last bcast time
    Time m_lastBcastTime;
};

} // namespace aomdvmp
} // namespace ns3

#endif /* AOMDVMPROUTINGPROTOCOL_H */
