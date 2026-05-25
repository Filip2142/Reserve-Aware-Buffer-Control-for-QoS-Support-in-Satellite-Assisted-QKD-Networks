/*
 * Copyright(c) 2020 DOTFEESA www.tk.etf.unsa.ba
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 *
 *
 * Author: Miralem Mehic <miralem.mehic@ieee.org>
 */

#include "qkd-control-container.h"
#include "ns3/node-list.h"
#include "ns3/names.h"

namespace ns3 {

QKDControlContainer::QKDControlContainer()
{
}

void
QKDControlContainer::Add(const QKDControlContainer& other)
{
  for(InterfaceVector::const_iterator i = other.m_list.begin(); i != other.m_list.end(); i++)
    {
      m_list.push_back(*i);
    }
}

QKDControlContainer::Iterator
QKDControlContainer::Begin() const
{
  return m_list.begin();
}

QKDControlContainer::Iterator
QKDControlContainer::End() const
{
  return m_list.end();
}

uint32_t
QKDControlContainer::GetN() const
{
  return m_list.size();
}

void
QKDControlContainer::Add(Ptr<QKDControl> qkde, uint32_t interface)
{
  m_list.push_back(std::make_pair(qkde, interface));
}
void QKDControlContainer::Add(std::pair<Ptr<QKDControl>, uint32_t> a)
{
  Add(a.first, a.second);
}

std::pair<Ptr<QKDControl>, uint32_t>
QKDControlContainer::Get(uint32_t i) const
{
  return m_list[i];
}


} // namespace ns3
