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

#include "aomdvmp-rtable.h"

#include "ns3/log.h"
#include "ns3/simulator.h"

#include <algorithm>
#include <iomanip>

namespace ns3
{

NS_LOG_COMPONENT_DEFINE("AomdvmpRoutingTable");

namespace aomdvmp
{

/*
 The Routing Table
 */

RoutingTableEntry::RoutingTableEntry(Ptr<NetDevice> dev,
                                     Ipv4Address dst,
                                     bool vSeqNo,
                                     uint32_t seqNo,
                                     Ipv4InterfaceAddress iface,
                                     uint16_t hops,
                                     Ipv4Address nextHop,
                                     Time lifetime)
    : m_ackTimer(Timer::CANCEL_ON_DESTROY),
      m_validSeqNo(vSeqNo),
      m_seqNo(seqNo),
      m_hops(hops),
      m_lifeTime(lifetime + Simulator::Now()),
      m_iface(iface),
      m_flag(VALID),
      m_reqCount(0),
      m_blackListState(false),
      m_blackListTimeout(Simulator::Now())
{
    m_ipv4Route = Create<Ipv4Route>();
    m_ipv4Route->SetDestination(dst);
    m_ipv4Route->SetGateway(nextHop);
    m_ipv4Route->SetSource(m_iface.GetLocal());
    m_ipv4Route->SetOutputDevice(dev);
    if (nextHop != Ipv4Address())
    {
        m_paths.push_back(PathEntry{nextHop, iface.GetLocal(), hops, m_lifeTime, m_lifeTime});
        m_advertisedHop = hops;
    }
}

RoutingTableEntry::~RoutingTableEntry()
{
}

bool
RoutingTableEntry::InsertPrecursor(Ipv4Address id)
{
    NS_LOG_FUNCTION(this << id);
    if (!LookupPrecursor(id))
    {
        m_precursorList.push_back(id);
        return true;
    }
    else
    {
        return false;
    }
}

bool
RoutingTableEntry::LookupPrecursor(Ipv4Address id)
{
    NS_LOG_FUNCTION(this << id);
    for (auto i = m_precursorList.begin(); i != m_precursorList.end(); ++i)
    {
        if (*i == id)
        {
            NS_LOG_LOGIC("Precursor " << id << " found");
            return true;
        }
    }
    NS_LOG_LOGIC("Precursor " << id << " not found");
    return false;
}

bool
RoutingTableEntry::DeletePrecursor(Ipv4Address id)
{
    NS_LOG_FUNCTION(this << id);
    auto i = std::remove(m_precursorList.begin(), m_precursorList.end(), id);
    if (i == m_precursorList.end())
    {
        NS_LOG_LOGIC("Precursor " << id << " not found");
        return false;
    }
    else
    {
        NS_LOG_LOGIC("Precursor " << id << " found");
        m_precursorList.erase(i, m_precursorList.end());
    }
    return true;
}

void
RoutingTableEntry::DeleteAllPrecursors()
{
    NS_LOG_FUNCTION(this);
    m_precursorList.clear();
}

bool
RoutingTableEntry::IsPrecursorListEmpty() const
{
    return m_precursorList.empty();
}

void
RoutingTableEntry::GetPrecursors(std::vector<Ipv4Address>& prec) const
{
    NS_LOG_FUNCTION(this);
    if (IsPrecursorListEmpty())
    {
        return;
    }
    for (auto i = m_precursorList.begin(); i != m_precursorList.end(); ++i)
    {
        bool result = true;
        for (auto j = prec.begin(); j != prec.end(); ++j)
        {
            if (*j == *i)
            {
                result = false;
                break;
            }
        }
        if (result)
        {
            prec.push_back(*i);
        }
    }
}

void
RoutingTableEntry::Invalidate(Time badLinkLifetime)
{
    NS_LOG_FUNCTION(this << badLinkLifetime.As(Time::S));
    if (m_flag == INVALID)
    {
        return;
    }
    m_flag = INVALID;
    m_reqCount = 0;
    if (m_validSeqNo)
    {
        m_seqNo++; // RFC 3561, section 6.11
    }
    ClearPaths();
    m_lifeTime = badLinkLifetime + Simulator::Now();
}

void
RoutingTableEntry::SyncPrimary()
{
    if (m_paths.empty())
    {
        return;
    }
    const PathEntry* best = &m_paths.front();
    Time last = best->expire;
    for (const auto& p : m_paths)
    {
        if (p.hopCount < best->hopCount)
        {
            best = &p;
        }
        last = std::max(last, p.expire);
    }
    // A fresh Ipv4Route object: routes handed out earlier must not change under way
    Ptr<Ipv4Route> r = Create<Ipv4Route>();
    r->SetDestination(m_ipv4Route->GetDestination());
    r->SetSource(m_iface.GetLocal());
    r->SetOutputDevice(m_ipv4Route->GetOutputDevice());
    r->SetGateway(best->nextHop);
    m_ipv4Route = r;
    m_hops = best->hopCount;
    m_lifeTime = last;
}

void
RoutingTableEntry::ClearPaths()
{
    m_paths.clear();
    m_advertisedHop = INFINITY_HOPS;
}

const PathEntry*
RoutingTableEntry::FindPath(Ipv4Address nextHop) const
{
    for (const auto& p : m_paths)
    {
        if (p.nextHop == nextHop)
        {
            return &p;
        }
    }
    return nullptr;
}

PathUpdate
RoutingTableEntry::OfferPath(uint32_t seqNo,
                             uint16_t advHop,
                             const PathEntry& path,
                             uint32_t maxPaths,
                             uint16_t maxHopDiff)
{
    NS_ASSERT(path.hopCount == advHop + 1);
    PurgePaths();
    int32_t diff = m_validSeqNo ? int32_t(seqNo) - int32_t(m_seqNo) : 1;
    if (diff < 0)
    {
        return PATH_REJECTED;
    }
    if (diff > 0 || m_paths.empty() || m_flag != VALID)
    {
        // Newer route information: previous paths are discarded (AOMDV route update rule). A live
        // one-hop path to the destination itself is always loop-free and is kept.
        PathEntry direct;
        bool haveDirect = false;
        if (m_flag == VALID)
        {
            if (const PathEntry* d = FindPath(m_ipv4Route->GetDestination()))
            {
                direct = *d;
                haveDirect = true;
            }
        }
        ClearPaths();
        if (haveDirect)
        {
            m_paths.push_back(direct);
        }
        m_seqNo = seqNo;
        m_validSeqNo = true;
        m_flag = VALID;
    }
    else if (m_advertisedHop != INFINITY_HOPS && m_advertisedHop <= advHop)
    {
        SyncPrimary();
        return PATH_REJECTED; // could form a loop
    }

    for (auto& p : m_paths)
    {
        if (p.nextHop == path.nextHop)
        {
            if (p.lastHop != path.lastHop)
            {
                SyncPrimary();
                return PATH_REJECTED;
            }
            p.hopCount = path.hopCount;
            p.expire = std::max(p.expire, path.expire);
            p.downstreamLlt = path.downstreamLlt;
            SyncPrimary();
            return PATH_REFRESHED;
        }
        if (p.lastHop == path.lastHop)
        {
            SyncPrimary();
            return PATH_REJECTED; // shares the last link
        }
    }
    if (!m_paths.empty())
    {
        uint16_t shortest = INFINITY_HOPS;
        auto longest = m_paths.begin();
        for (auto i = m_paths.begin(); i != m_paths.end(); ++i)
        {
            shortest = std::min(shortest, i->hopCount);
            if (i->hopCount > longest->hopCount)
            {
                longest = i;
            }
        }
        if (path.hopCount > shortest + maxHopDiff)
        {
            SyncPrimary();
            return PATH_REJECTED;
        }
        if (m_paths.size() >= maxPaths)
        {
            if (path.hopCount >= longest->hopCount)
            {
                SyncPrimary();
                return PATH_REJECTED;
            }
            m_paths.erase(longest);
        }
    }
    m_paths.push_back(path);
    SyncPrimary();
    return PATH_ADDED;
}

void
RoutingTableEntry::SetDirectPath(const PathEntry& path, bool seqValid, uint32_t seqNo)
{
    if (seqValid && (!m_validSeqNo || int32_t(seqNo) - int32_t(m_seqNo) > 0))
    {
        m_seqNo = seqNo;
        m_validSeqNo = true;
    }
    PathEntry p = path;
    if (m_flag == VALID)
    {
        if (const PathEntry* old = FindPath(path.nextHop))
        {
            p.expire = std::max(p.expire, old->expire);
        }
    }
    m_paths.clear();
    m_paths.push_back(p);
    m_advertisedHop = p.hopCount;
    m_flag = VALID;
    SyncPrimary();
}

uint16_t
RoutingTableEntry::Advertise()
{
    if (m_advertisedHop == INFINITY_HOPS)
    {
        uint16_t h = 0;
        for (const auto& p : m_paths)
        {
            h = std::max(h, p.hopCount);
        }
        m_advertisedHop = h;
    }
    return m_advertisedHop;
}

bool
RoutingTableEntry::RemovePath(Ipv4Address nextHop)
{
    for (auto i = m_paths.begin(); i != m_paths.end(); ++i)
    {
        if (i->nextHop == nextHop)
        {
            m_paths.erase(i);
            SyncPrimary();
            return true;
        }
    }
    return false;
}

void
RoutingTableEntry::PurgePaths()
{
    Time now = Simulator::Now();
    size_t n = m_paths.size();
    m_paths.erase(std::remove_if(m_paths.begin(),
                                 m_paths.end(),
                                 [now](const PathEntry& p) { return p.expire < now; }),
                  m_paths.end());
    if (m_paths.size() != n)
    {
        SyncPrimary();
    }
}

void
RoutingTableEntry::RefreshPath(Ipv4Address nextHop, Time lt)
{
    for (auto& p : m_paths)
    {
        if (p.nextHop == nextHop)
        {
            p.expire = std::max(p.expire, Simulator::Now() + lt);
            m_lifeTime = std::max(m_lifeTime, p.expire);
        }
    }
}

void
RoutingTableEntry::Print(Ptr<OutputStreamWrapper> stream, Time::Unit unit /* = Time::S */) const
{
    std::ostream* os = stream->GetStream();
    // Copy the current ostream state
    std::ios oldState(nullptr);
    oldState.copyfmt(*os);

    *os << std::resetiosflags(std::ios::adjustfield) << std::setiosflags(std::ios::left);

    std::ostringstream dest;
    std::ostringstream gw;
    std::ostringstream iface;
    std::ostringstream expire;
    dest << m_ipv4Route->GetDestination();
    gw << m_ipv4Route->GetGateway();
    iface << m_iface.GetLocal();
    expire << std::setprecision(2) << (m_lifeTime - Simulator::Now()).As(unit);
    *os << std::setw(16) << dest.str();
    *os << std::setw(16) << gw.str();
    *os << std::setw(16) << iface.str();
    *os << std::setw(16);
    switch (m_flag)
    {
    case VALID: {
        *os << "UP";
        break;
    }
    case INVALID: {
        *os << "DOWN";
        break;
    }
    case IN_SEARCH: {
        *os << "IN_SEARCH";
        break;
    }
    }

    *os << std::setw(16) << expire.str();
    *os << m_hops << " paths=" << m_paths.size() << std::endl;
    // Restore the previous ostream state
    (*os).copyfmt(oldState);
}

/*
 The Routing Table
 */

RoutingTable::RoutingTable(Time t)
    : m_badLinkLifetime(t)
{
}

bool
RoutingTable::LookupRoute(Ipv4Address id, RoutingTableEntry& rt)
{
    NS_LOG_FUNCTION(this << id);
    Purge();
    if (m_ipv4AddressEntry.empty())
    {
        NS_LOG_LOGIC("Route to " << id << " not found; m_ipv4AddressEntry is empty");
        return false;
    }
    auto i = m_ipv4AddressEntry.find(id);
    if (i == m_ipv4AddressEntry.end())
    {
        NS_LOG_LOGIC("Route to " << id << " not found");
        return false;
    }
    rt = i->second;
    NS_LOG_LOGIC("Route to " << id << " found");
    return true;
}

bool
RoutingTable::LookupValidRoute(Ipv4Address id, RoutingTableEntry& rt)
{
    NS_LOG_FUNCTION(this << id);
    if (!LookupRoute(id, rt))
    {
        NS_LOG_LOGIC("Route to " << id << " not found");
        return false;
    }
    NS_LOG_LOGIC("Route to " << id << " flag is "
                             << ((rt.GetFlag() == VALID) ? "valid" : "not valid"));
    return (rt.GetFlag() == VALID);
}

bool
RoutingTable::DeleteRoute(Ipv4Address dst)
{
    NS_LOG_FUNCTION(this << dst);
    Purge();
    if (m_ipv4AddressEntry.erase(dst) != 0)
    {
        NS_LOG_LOGIC("Route deletion to " << dst << " successful");
        return true;
    }
    NS_LOG_LOGIC("Route deletion to " << dst << " not successful");
    return false;
}

bool
RoutingTable::AddRoute(RoutingTableEntry& rt)
{
    NS_LOG_FUNCTION(this);
    Purge();
    if (rt.GetFlag() != IN_SEARCH)
    {
        rt.SetRreqCnt(0);
    }
    auto result = m_ipv4AddressEntry.insert(std::make_pair(rt.GetDestination(), rt));
    return result.second;
}

bool
RoutingTable::Update(RoutingTableEntry& rt)
{
    NS_LOG_FUNCTION(this);
    auto i = m_ipv4AddressEntry.find(rt.GetDestination());
    if (i == m_ipv4AddressEntry.end())
    {
        NS_LOG_LOGIC("Route update to " << rt.GetDestination() << " fails; not found");
        return false;
    }
    i->second = rt;
    if (i->second.GetFlag() != IN_SEARCH)
    {
        NS_LOG_LOGIC("Route update to " << rt.GetDestination() << " set RreqCnt to 0");
        i->second.SetRreqCnt(0);
    }
    return true;
}

bool
RoutingTable::SetEntryState(Ipv4Address id, RouteFlags state)
{
    NS_LOG_FUNCTION(this);
    auto i = m_ipv4AddressEntry.find(id);
    if (i == m_ipv4AddressEntry.end())
    {
        NS_LOG_LOGIC("Route set entry state to " << id << " fails; not found");
        return false;
    }
    i->second.SetFlag(state);
    i->second.SetRreqCnt(0);
    NS_LOG_LOGIC("Route set entry state to " << id << ": new state is " << state);
    return true;
}

void
RoutingTable::GetListOfDestinationWithNextHop(Ipv4Address nextHop,
                                              std::map<Ipv4Address, uint32_t>& unreachable)
{
    NS_LOG_FUNCTION(this);
    Purge();
    unreachable.clear();
    for (auto i = m_ipv4AddressEntry.begin(); i != m_ipv4AddressEntry.end(); ++i)
    {
        if (i->second.GetFlag() == VALID && i->second.FindPath(nextHop))
        {
            NS_LOG_LOGIC("Unreachable insert " << i->first << " " << i->second.GetSeqNo());
            unreachable.insert(std::make_pair(i->first, i->second.GetSeqNo()));
        }
    }
}

void
RoutingTable::InvalidateRoutesWithDst(const std::map<Ipv4Address, uint32_t>& unreachable)
{
    NS_LOG_FUNCTION(this);
    Purge();
    for (auto i = m_ipv4AddressEntry.begin(); i != m_ipv4AddressEntry.end(); ++i)
    {
        for (auto j = unreachable.begin(); j != unreachable.end(); ++j)
        {
            if ((i->first == j->first) && (i->second.GetFlag() == VALID))
            {
                NS_LOG_LOGIC("Invalidate route with destination address " << i->first);
                i->second.Invalidate(m_badLinkLifetime);
            }
        }
    }
}

bool
RoutingTable::RemovePath(Ipv4Address dst, Ipv4Address nextHop, uint32_t reportedSeq, uint32_t& seq)
{
    Purge();
    auto i = m_ipv4AddressEntry.find(dst);
    if (i == m_ipv4AddressEntry.end() || i->second.GetFlag() != VALID ||
        !i->second.RemovePath(nextHop) || !i->second.GetPaths().empty())
    {
        return false;
    }
    i->second.Invalidate(m_badLinkLifetime);
    if (reportedSeq != 0 && int32_t(reportedSeq) - int32_t(i->second.GetSeqNo()) > 0)
    {
        i->second.SetSeqNo(reportedSeq);
    }
    seq = i->second.GetSeqNo();
    return true;
}

void
RoutingTable::DeleteAllRoutesFromInterface(Ipv4InterfaceAddress iface)
{
    NS_LOG_FUNCTION(this);
    if (m_ipv4AddressEntry.empty())
    {
        return;
    }
    for (auto i = m_ipv4AddressEntry.begin(); i != m_ipv4AddressEntry.end();)
    {
        if (i->second.GetInterface() == iface)
        {
            auto tmp = i;
            ++i;
            m_ipv4AddressEntry.erase(tmp);
        }
        else
        {
            ++i;
        }
    }
}

void
RoutingTable::Purge()
{
    NS_LOG_FUNCTION(this);
    if (m_ipv4AddressEntry.empty())
    {
        return;
    }
    for (auto i = m_ipv4AddressEntry.begin(); i != m_ipv4AddressEntry.end();)
    {
        if (i->second.GetFlag() == VALID)
        {
            i->second.PurgePaths();
            if (i->second.GetPaths().empty())
            {
                i->second.Invalidate(m_badLinkLifetime);
            }
        }
        if (i->second.GetLifeTime() < Seconds(0))
        {
            if (i->second.GetFlag() == INVALID)
            {
                auto tmp = i;
                ++i;
                m_ipv4AddressEntry.erase(tmp);
            }
            else if (i->second.GetFlag() == VALID)
            {
                NS_LOG_LOGIC("Invalidate route with destination address " << i->first);
                i->second.Invalidate(m_badLinkLifetime);
                ++i;
            }
            else
            {
                ++i;
            }
        }
        else
        {
            ++i;
        }
    }
}

void
RoutingTable::Purge(std::map<Ipv4Address, RoutingTableEntry>& table) const
{
    NS_LOG_FUNCTION(this);
    if (table.empty())
    {
        return;
    }
    for (auto i = table.begin(); i != table.end();)
    {
        if (i->second.GetLifeTime() < Seconds(0))
        {
            if (i->second.GetFlag() == INVALID)
            {
                auto tmp = i;
                ++i;
                table.erase(tmp);
            }
            else if (i->second.GetFlag() == VALID)
            {
                NS_LOG_LOGIC("Invalidate route with destination address " << i->first);
                i->second.Invalidate(m_badLinkLifetime);
                ++i;
            }
            else
            {
                ++i;
            }
        }
        else
        {
            ++i;
        }
    }
}

bool
RoutingTable::MarkLinkAsUnidirectional(Ipv4Address neighbor, Time blacklistTimeout)
{
    NS_LOG_FUNCTION(this << neighbor << blacklistTimeout.As(Time::S));
    auto i = m_ipv4AddressEntry.find(neighbor);
    if (i == m_ipv4AddressEntry.end())
    {
        NS_LOG_LOGIC("Mark link unidirectional to  " << neighbor << " fails; not found");
        return false;
    }
    i->second.SetUnidirectional(true);
    i->second.SetBlacklistTimeout(blacklistTimeout);
    i->second.SetRreqCnt(0);
    NS_LOG_LOGIC("Set link to " << neighbor << " to unidirectional");
    return true;
}

void
RoutingTable::Print(Ptr<OutputStreamWrapper> stream, Time::Unit unit /* = Time::S */) const
{
    std::map<Ipv4Address, RoutingTableEntry> table = m_ipv4AddressEntry;
    Purge(table);
    std::ostream* os = stream->GetStream();
    // Copy the current ostream state
    std::ios oldState(nullptr);
    oldState.copyfmt(*os);

    *os << std::resetiosflags(std::ios::adjustfield) << std::setiosflags(std::ios::left);
    *os << "\nAODV Routing table\n";
    *os << std::setw(16) << "Destination";
    *os << std::setw(16) << "Gateway";
    *os << std::setw(16) << "Interface";
    *os << std::setw(16) << "Flag";
    *os << std::setw(16) << "Expire";
    *os << "Hops" << std::endl;
    for (auto i = table.begin(); i != table.end(); ++i)
    {
        i->second.Print(stream, unit);
    }
    *stream->GetStream() << "\n";
}

} // namespace aomdvmp
} // namespace ns3
