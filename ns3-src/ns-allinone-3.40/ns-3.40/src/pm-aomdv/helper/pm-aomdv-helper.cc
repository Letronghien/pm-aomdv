#include "ns3/double.h"
/* -*- Mode:C++; c-file-style:"gnu"; indent-tabs-mode:nil; -*- */
#include "pm-aomdv-helper.h"
#include "../model/pm-aomdv-routing-protocol.h"

namespace ns3 {

PmAomdvHelper::PmAomdvHelper ()
{
  m_agentFactory.SetTypeId ("ns3::pm_aomdv::RoutingProtocol");
}

PmAomdvHelper::PmAomdvHelper (const PmAomdvHelper & o)
  : m_agentFactory (o.m_agentFactory)
{
}

PmAomdvHelper *
PmAomdvHelper::Copy () const
{
  return new PmAomdvHelper (*this);
}

Ptr<Ipv4RoutingProtocol>
PmAomdvHelper::Create (Ptr<Node> node) const
{
  Ptr<pm_aomdv::RoutingProtocol> agent =
    m_agentFactory.Create<pm_aomdv::RoutingProtocol> ();
  node->AggregateObject (agent);
  return agent;
}

void
PmAomdvHelper::Set (std::string name, const AttributeValue & value)
{
  m_agentFactory.Set (name, value);
}

void PmAomdvHelper::SetBeta (double beta)
{
  m_agentFactory.Set ("Beta", DoubleValue (beta));
}

void PmAomdvHelper::SetLambda (double lambda)
{
  m_agentFactory.Set ("Lambda", DoubleValue (lambda));
}

} // namespace ns3
