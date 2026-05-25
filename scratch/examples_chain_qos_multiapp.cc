/*
 * Copyright (c) 2022 www.tk.etf.unsa.ba
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 * Author:  Emir Dervisevic <emir.dervisevic@etf.unsa.ba>
 *          Miralem Mehic <miralem.mehic@ieee.org>
 */ 

#include <fstream>
#include "ns3/core-module.h"
#include "ns3/applications-module.h"
#include "ns3/internet-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/mobility-module.h"
#include "ns3/point-to-point-module.h"
#include "ns3/gnuplot.h"

#include "ns3/qkd-link-helper.h"
#include "ns3/qkd-app-helper.h"
#include "ns3/qkd-app-004.h"

#include "ns3/network-module.h"
#include "ns3/internet-apps-module.h"
#include "ns3/netanim-module.h"

#include "ns3/mobility-model.h"
#include "ns3/data-rate.h"
#include <cmath>

#include "ns3/q-buffer.h"

///////////
#include <sstream>
#include <filesystem>

#include <cctype>   // přidej k includes nahoře (kvůli std::isdigit)

#include <iomanip>
#include <vector>
#include <set>
#include <algorithm>



using namespace ns3;

NS_LOG_COMPONENT_DEFINE ("QKD_ETSI004");

uint32_t showKeyAdded = 0;
uint32_t showKeyServed = 0;

 
std::map<std::string, std::map<std::string, uint32_t> > m_generatedKeys;
std::map<std::string, std::map<std::string, uint32_t> > m_servedKeys;

std::map<std::string, std::pair<uint32_t, uint32_t> > m_dataAppSent;
std::map<std::string, std::pair<uint32_t, uint32_t> > m_dataAppReveived;
std::map<std::string, std::pair<uint32_t, uint32_t> > m_dataSigSent;
std::map<std::string, std::pair<uint32_t, uint32_t> > m_dataSigReceived;
std::map<std::string, std::pair<uint32_t, uint32_t> > m_dataKmSent;
std::map<std::string, std::pair<uint32_t, uint32_t> > m_dataKmReceived;
std::map<std::string, uint32_t> m_missedSendPacketCalls;

std::map<uint32_t, uint64_t> g_relayBorrowedBitsByDstKm;
std::map<uint32_t, uint64_t> g_relayReserveUsedBelowThrBitsByDstKm;
std::map<uint32_t, uint64_t> g_relayServedWhileBelowThrBitsByDstKm;
std::map<uint32_t, uint64_t> g_relayBorrowEventsByDstKm;

std::map<uint32_t, uint64_t> g_relayFlowDebtBitsByDstKm;
std::map<uint32_t, uint64_t> g_remoteRelayUrgencyBitsByDstKm;

struct AppFlowMeta
{
    std::string flowLabel;
    uint32_t dstNodeId = 0;
    uint32_t dstKmNodeId = 0;
    uint32_t configuredRateBps = 0;
    uint32_t priority = 0;
};

std::map<std::string, AppFlowMeta> g_appFlowMeta;      // appId -> flow meta
std::map<std::string, AppFlowMeta> g_appCtxMeta;       // "nodeId:appIdx" -> flow meta

std::map<std::string, std::string> g_flowKeyToTxAppId; // "flowLabel|dstKmNodeId" -> sender appId
std::map<std::string, std::string> g_rxAppIdToTxAppId; // receiver appId -> sender appId

static int
ExtractIndexLocal(const std::string& ctx, const std::string& token)
{
    auto p = ctx.find(token);
    if (p == std::string::npos) return -1;
    p += token.size();

    size_t e = p;
    while (e < ctx.size() && std::isdigit(static_cast<unsigned char>(ctx[e])))
    {
        ++e;
    }

    if (e == p) return -1;
    return std::stoi(ctx.substr(p, e - p));
}

static bool
ExtractNodeAndAppFromContext(const std::string& ctx, uint32_t& nodeId, uint32_t& appIdx)
{
    int n = ExtractIndexLocal(ctx, "/NodeList/");
    if (n < 0) n = ExtractIndexLocal(ctx, "NodeList/");

    int a = ExtractIndexLocal(ctx, "/ApplicationList/");
    if (a < 0) a = ExtractIndexLocal(ctx, "ApplicationList/");

    if (n < 0 || a < 0)
    {
        return false;
    }

    nodeId = static_cast<uint32_t>(n);
    appIdx = static_cast<uint32_t>(a);
    return true;
}

static std::string
MakeAppCtxKey(uint32_t nodeId, uint32_t appIdx)
{
    return std::to_string(nodeId) + ":" + std::to_string(appIdx);
}

static void
RememberFlowMetaFromContext(const std::string& context, const std::string& appId)
{
    if (g_appFlowMeta.find(appId) != g_appFlowMeta.end())
    {
        return;
    }

    uint32_t nodeId = 0;
    uint32_t appIdx = 0;
    if (!ExtractNodeAndAppFromContext(context, nodeId, appIdx))
    {
        return;
    }

    auto it = g_appCtxMeta.find(MakeAppCtxKey(nodeId, appIdx));
    if (it != g_appCtxMeta.end())
    {
        g_appFlowMeta[appId] = it->second;
    }
}

static AppFlowMeta
GetFlowMetaOrDefault(const std::string& appId)
{
    auto it = g_appFlowMeta.find(appId);
    if (it != g_appFlowMeta.end())
    {
        return it->second;
    }

    AppFlowMeta meta;
    meta.flowLabel = "unknown";
    return meta;
}

static std::string
MakeFlowKey(const AppFlowMeta& meta)
{
    return meta.flowLabel + "|" + std::to_string(meta.dstKmNodeId);
}

static std::string
GetCanonicalTxAppId(const std::string& appId)
{
    auto direct = g_rxAppIdToTxAppId.find(appId);
    if (direct != g_rxAppIdToTxAppId.end())
    {
        return direct->second;
    }

    auto metaIt = g_appFlowMeta.find(appId);
    if (metaIt == g_appFlowMeta.end())
    {
        return appId;
    }

    const AppFlowMeta& meta = metaIt->second;
    if (meta.flowLabel == "unknown")
    {
        return appId;
    }

    auto txIt = g_flowKeyToTxAppId.find(MakeFlowKey(meta));
    if (txIt != g_flowKeyToTxAppId.end())
    {
        return txIt->second;
    }

    return appId;
}

static int
FindAppIndexOnNode(Ptr<Node> node, Ptr<Application> app)
{
    if (!node || !app)
    {
        return -1;
    }

    for (uint32_t i = 0; i < node->GetNApplications(); ++i)
    {
        if (node->GetApplication(i) == app)
        {
            return static_cast<int>(i);
        }
    }

    return -1;
}

static void
RegisterFlowMetaForApps(const ApplicationContainer& apps,
                        const std::string& flowLabel,
                        uint32_t dstNodeId,
                        uint32_t dstKmNodeId,
                        uint32_t configuredRateBps,
                        uint32_t priority)
{
    for (uint32_t i = 0; i < apps.GetN(); ++i)
    {
        Ptr<Application> app = apps.Get(i);
        if (!app)
        {
            continue;
        }

        Ptr<Node> node = app->GetNode();
        if (!node)
        {
            continue;
        }

        int appIdx = FindAppIndexOnNode(node, app);
        if (appIdx < 0)
        {
            continue;
        }

        AppFlowMeta meta;
        meta.flowLabel = flowLabel;
        meta.dstNodeId = dstNodeId;
        meta.dstKmNodeId = dstKmNodeId;
        meta.configuredRateBps = configuredRateBps;
        meta.priority = priority;

        g_appCtxMeta[MakeAppCtxKey(node->GetId(), static_cast<uint32_t>(appIdx))] = meta;
    }
}

void
KeyGenerated(std::string context, const std::string& appId, const std::string& keyId, const uint32_t& amountInBits)
{   
    m_generatedKeys[appId][keyId] += amountInBits;    
}

void
KeyServed (std::string context, const std::string& appId, const std::string& keyId, const uint32_t& amountInBits)
{   
    m_servedKeys[appId][keyId] += amountInBits;
}

/*void
SentPacket(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataAppSent.find(appId);
    if(it == m_dataAppSent.end())
        m_dataAppSent.insert(std::make_pair(appId, std::make_pair(1, p->GetSize() )) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}*/

void
SentPacket(std::string context, const std::string& appId, Ptr<const Packet> p)
{
    RememberFlowMetaFromContext(context, appId);

    auto metaIt = g_appFlowMeta.find(appId);
    if (metaIt != g_appFlowMeta.end() && metaIt->second.flowLabel != "unknown")
    {
        g_flowKeyToTxAppId[MakeFlowKey(metaIt->second)] = appId;
    }

    auto it = m_dataAppSent.find(appId);
    if(it == m_dataAppSent.end())
        m_dataAppSent.insert(std::make_pair(appId, std::make_pair(1, p->GetSize() )));
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

/*void MissedSendPacketCall (std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_missedSendPacketCalls.find(appId);
    if(it == m_missedSendPacketCalls.end())
        m_missedSendPacketCalls.insert(std::make_pair(appId, 1));
    else
        it->second++;
}*/

void MissedSendPacketCall (std::string context, const std::string& appId, Ptr<const Packet> p)
{
    RememberFlowMetaFromContext(context, appId);

    auto it = m_missedSendPacketCalls.find(appId);
    if(it == m_missedSendPacketCalls.end())
        m_missedSendPacketCalls.insert(std::make_pair(appId, 1));
    else
        it->second++;
}

/*void
ReceivedPacket(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataAppReveived.find(appId);
    if(it == m_dataAppReveived.end())
        m_dataAppReveived.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}*/

void
ReceivedPacket(std::string context, const std::string& appId, Ptr<const Packet> p)
{
    RememberFlowMetaFromContext(context, appId);

    std::string canonicalAppId = GetCanonicalTxAppId(appId);

    auto metaIt = g_appFlowMeta.find(appId);
    if (metaIt != g_appFlowMeta.end() && metaIt->second.flowLabel != "unknown")
    {
        auto txIt = g_flowKeyToTxAppId.find(MakeFlowKey(metaIt->second));
        if (txIt != g_flowKeyToTxAppId.end())
        {
            canonicalAppId = txIt->second;
            g_rxAppIdToTxAppId[appId] = canonicalAppId;
        }
    }

    auto it = m_dataAppReveived.find(canonicalAppId);
    if(it == m_dataAppReveived.end())
        m_dataAppReveived.insert(std::make_pair(canonicalAppId, std::make_pair(1, p->GetSize())));
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void
SentPacketSig(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataSigSent.find(appId);
    if(it == m_dataSigSent.end())
        m_dataSigSent.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void
ReceivedPacketSig(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataSigReceived.find(appId);
    if(it == m_dataSigReceived.end())
        m_dataSigReceived.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void
SentPacketToKMS(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataKmSent.find(appId);
    if(it == m_dataKmSent.end())
        m_dataKmSent.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void
ReceivedPacketFromKMS(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataKmReceived.find(appId);
    if(it == m_dataKmReceived.end())
        m_dataKmReceived.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void
Ratio(){
    std::cout << "\n\nAPPLICATION STATS:\n";
    std::cout << "\n\tAPP-APP Data Packets Sent:";
    for(const auto &el: m_dataAppSent)
        std::cout << "\n\t\tApplication ID:\t" << el.first
        << "\tNumber:\t" << el.second.first << "\t\tBytes:\t" << el.second.second;
    std::cout << "\n\n\tAPP-APP Data Packets Received:";
    for(const auto &el: m_dataAppReveived)
        std::cout << "\n\t\tApplication ID:\t" << el.first
        << "\tNumber:\t" << el.second.first << "\t\tBytes:\t" << el.second.second;
    std::cout << "\n\n\tMissed Send Packet Calls:";
    for(const auto &el: m_missedSendPacketCalls)
        std::cout << "\n\t\tApplication ID:\t" << el.first << "\tNumber:\t" << el.second;
    std::cout << "\n\n\tAPP-APP Signaling Packets Sent:";
    for(const auto &el: m_dataSigSent)
        std::cout << "\n\t\tApplication ID:\t" << el.first
        << "\tNumber:\t" << el.second.first << "\t\tBytes:\t" << el.second.second;
    std::cout << "\n\n\tAPP-APP Signaling Packets Received:";
    for(const auto &el: m_dataSigReceived)
        std::cout << "\n\t\tApplication ID:\t" << el.first
        << "\tNumber:\t" << el.second.first << "\t\tBytes:\t" << el.second.second;
    std::cout << "\n\n\tAPP-KM Packets Sent:";
    for(const auto &el: m_dataKmSent)
        std::cout << "\n\t\tApplication ID:\t" << el.first
        << "\tNumber:\t" << el.second.first << "\t\tBytes:\t" << el.second.second;
    std::cout << "\n\n\tAPP-KM Packets Received:";
    for(const auto &el: m_dataKmReceived)
        std::cout << "\n\t\tApplication ID:\t" << el.first
        << "\tNumber:\t" << el.second.first << "\t\tBytes:\t" << el.second.second;


    std::cout << "\n\nQKD LINK STATS:\n";
    for (const auto &el: m_generatedKeys){
        for(const auto &el1 : el.second)
            std::cout << "\n\t QKDSystem link: " << el.first << "\t keyId: "<< el1.first << "\t Size: " << el1.second / 2 << " (bits)";
    }

    std::cout << "\n\nSERVICE STATS:\n";
    for(auto const &el: m_servedKeys){
        std::cout << "\n\tApplication ID:\t" << el.first;
        for(auto const &el1: el.second)   
            std::cout << "\n\t\tKey ID:\t" << el1.first << "\t Size: " << el1.second << " (bits)";
        std::cout << "\n";
    }
}

////////////////////////////////////////////////// 12.03.2026
static std::pair<uint64_t, uint64_t>
SumPacketMap(const std::map<std::string, std::pair<uint32_t, uint32_t>>& m)
{
    uint64_t nPackets = 0;
    uint64_t nBytes = 0;
    for (const auto& kv : m)
    {
        nPackets += kv.second.first;
        nBytes   += kv.second.second;
    }
    return {nPackets, nBytes};
}

static uint64_t
SumScalarMap(const std::map<std::string, uint32_t>& m)
{
    uint64_t s = 0;
    for (const auto& kv : m)
    {
        s += kv.second;
    }
    return s;
}

static std::vector<std::string>
SplitCsvLineSimple(const std::string& line)
{
    std::vector<std::string> out;
    std::stringstream ss(line);
    std::string item;
    while (std::getline(ss, item, ';'))
    {
        out.push_back(item);
    }
    return out;
}

static std::map<std::string, std::string>
ReadAggregateRowByType(const std::string& fileName, const std::string& wantedType)
{
    std::ifstream f(fileName.c_str());
    std::map<std::string, std::string> row;
    if (!f.is_open())
    {
        std::cerr << "Cannot open aggregate CSV for reading: " << fileName << "\n";
        return row;
    }

    std::string headerLine, line;
    if (!std::getline(f, headerLine))
    {
        return row;
    }

    std::vector<std::string> header = SplitCsvLineSimple(headerLine);

    while (std::getline(f, line))
    {
        if (line.empty()) continue;
        std::vector<std::string> vals = SplitCsvLineSimple(line);
        if (vals.size() != header.size()) continue;

        std::map<std::string, std::string> tmp;
        for (size_t i = 0; i < header.size(); ++i)
        {
            tmp[header[i]] = vals[i];
        }

        auto it = tmp.find("bufType");
        if (it != tmp.end() && it->second == wantedType)
        {
            return tmp;
        }
    }

    return row;
}

static std::string
GetOr0(const std::map<std::string, std::string>& m, const std::string& key)
{
    auto it = m.find(key);
    if (it == m.end()) return "0";
    return it->second;
}


static double
ToDoubleOr0(const std::map<std::string, std::string>& m, const std::string& key)
{
    auto it = m.find(key);
    if (it == m.end() || it->second.empty()) return 0.0;
    try
    {
        return std::stod(it->second);
    }
    catch (...)
    {
        return 0.0;
    }
}

static std::pair<uint64_t, uint64_t>
GetPacketMapValue(const std::map<std::string, std::pair<uint32_t, uint32_t>>& m,
                  const std::string& appId)
{
    auto it = m.find(appId);
    if (it == m.end())
    {
        return {0, 0};
    }
    return {it->second.first, it->second.second};
}

static uint64_t
GetScalarMapValue(const std::map<std::string, uint32_t>& m,
                  const std::string& appId)
{
    auto it = m.find(appId);
    if (it == m.end())
    {
        return 0;
    }
    return it->second;
}

static uint64_t
SumServedKeyBitsForApp(const std::string& appId)
{
    auto it = m_servedKeys.find(appId);
    if (it == m_servedKeys.end())
    {
        return 0;
    }

    uint64_t total = 0;
    for (const auto& kv : it->second)
    {
        total += kv.second;
    }
    return total;
}

static std::vector<std::string>
CollectSenderAppIds()
{
    std::set<std::string> ids;

    // Real sender-side application IDs only.
    // These are the appIds that actually attempted to send application data.
    // Do NOT use signaling/KMS/served-key maps here, because they also contain
    // peer-side IDs (master/slave pair), which would incorrectly double the
    // number of applications in QoS statistics.
    for (const auto& kv : m_dataAppSent)
    {
        ids.insert(kv.first);
    }

    for (const auto& kv : m_missedSendPacketCalls)
    {
        ids.insert(kv.first);
    }

    return std::vector<std::string>(ids.begin(), ids.end());
}

static double
JainFairness(const std::vector<double>& xs)
{
    if (xs.empty())
    {
        return 0.0;
    }

    double sum = 0.0;
    double sumSq = 0.0;
    size_t n = 0;

    for (double x : xs)
    {
        if (x < 0.0) continue;
        sum += x;
        sumSq += x * x;
        ++n;
    }

    if (n == 0 || sumSq <= 0.0)
    {
        return 0.0;
    }

    return (sum * sum) / (static_cast<double>(n) * sumSq);
}

static std::string
FormatRateForTag(uint32_t rateBps)
{
    std::ostringstream os;
    if (rateBps % 1000 == 0)
    {
        os << (rateBps / 1000) << "k";
    }
    else
    {
        os << rateBps << "bps";
    }
    return os.str();
}

static std::string
BuildLoadTag(uint32_t appRateToN6,
             uint32_t appRateToN8,
             uint32_t appRateToN10)
{
    std::ostringstream os;
    os << "n6-"  << FormatRateForTag(appRateToN6)
       << "_n8-" << FormatRateForTag(appRateToN8)
       << "_n10-" << FormatRateForTag(appRateToN10);
    return os.str();
}

static uint32_t
BuildTotalOfferedRate(uint32_t appRateToN6,
                      uint32_t appRateToN8,
                      uint32_t appRateToN10)
{
    return appRateToN6 + appRateToN8 + appRateToN10;
}

/*
static void
CollectRelayBorrowStatsFromAllKms(const NodeContainer& nodes)
{
    g_relayBorrowedBitsByDstKm.clear();
    g_relayBelowThrBitsByDstKm.clear();
    g_relayBorrowEventsByDstKm.clear();

    std::set<std::pair<uint32_t, uint32_t>> seenNodeDst;

    for (uint32_t ni = 0; ni < nodes.GetN(); ++ni)
    {
        Ptr<Node> node = nodes.Get(ni);
        if (!node)
        {
            continue;
        }

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            for (const auto& kv : g_appCtxMeta)
            {
                const AppFlowMeta& meta = kv.second;
                if (meta.dstKmNodeId == 0)
                {
                    continue;
                }

                const auto key = std::make_pair(node->GetId(), meta.dstKmNodeId);
                if (!seenNodeDst.insert(key).second)
                {
                    continue;
                }

                g_relayBorrowedBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowedBitsForDst(meta.dstKmNodeId);

                g_relayBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayBorrowEventsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowEventsForDst(meta.dstKmNodeId);
            }
        }
    }
}*/

/*
static void
CollectRelayBorrowStatsFromAllKms(const NodeContainer& nodes)
{
    g_relayBorrowedBitsByDstKm.clear();
    g_relayReserveUsedBelowThrBitsByDstKm.clear();
    g_relayServedWhileBelowThrBitsByDstKm.clear();
    g_relayBorrowEventsByDstKm.clear();

    std::set<std::pair<uint32_t, uint32_t>> seenNodeDst;

    for (uint32_t ni = 0; ni < nodes.GetN(); ++ni)
    {
        Ptr<Node> node = nodes.Get(ni);
        if (!node)
        {
            continue;
        }

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            for (const auto& kv : g_appCtxMeta)
            {
                const AppFlowMeta& meta = kv.second;
                if (meta.dstKmNodeId == 0)
                {
                    continue;
                }

                const auto key = std::make_pair(node->GetId(), meta.dstKmNodeId);
                if (!seenNodeDst.insert(key).second)
                {
                    continue;
                }

                g_relayBorrowedBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowedBitsForDst(meta.dstKmNodeId);

                g_relayReserveUsedBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayServedWhileBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayServedWhileBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayBorrowEventsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowEventsForDst(meta.dstKmNodeId);
            }
        }
    }
}*/
static void
CollectRelayBorrowStatsFromAllKms(const NodeContainer& nodes)
{
    g_relayBorrowedBitsByDstKm.clear();
    g_relayReserveUsedBelowThrBitsByDstKm.clear();
    g_relayServedWhileBelowThrBitsByDstKm.clear();
    g_relayBorrowEventsByDstKm.clear();
    g_relayFlowDebtBitsByDstKm.clear();
    g_remoteRelayUrgencyBitsByDstKm.clear();

    std::set<std::pair<uint32_t, uint32_t>> seenNodeDst;

    for (uint32_t ni = 0; ni < nodes.GetN(); ++ni)
    {
        Ptr<Node> node = nodes.Get(ni);
        if (!node)
        {
            continue;
        }

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            for (const auto& kv : g_appCtxMeta)
            {
                const AppFlowMeta& meta = kv.second;
                if (meta.dstKmNodeId == 0)
                {
                    continue;
                }

                const auto key = std::make_pair(node->GetId(), meta.dstKmNodeId);
                if (!seenNodeDst.insert(key).second)
                {
                    continue;
                }

                /*g_relayBorrowedBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowedBitsForDst(meta.dstKmNodeId);

                g_relayReserveUsedBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayServedWhileBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayServedWhileBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayBorrowEventsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowEventsForDst(meta.dstKmNodeId);

                g_relayFlowDebtBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayFlowDebtBitsForDst(meta.dstKmNodeId);

                g_remoteRelayUrgencyBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRemoteRelayUrgencyBitsForDst(meta.dstKmNodeId);*/
                
                const uint64_t borrowedBits =
                    kms->GetRelayBorrowedBitsForDst(meta.dstKmNodeId);

                const uint64_t reserveBelowThrBits =
                    kms->GetRelayBelowThrBitsForDst(meta.dstKmNodeId);

                const uint64_t servedBelowThrBits =
                    kms->GetRelayServedWhileBelowThrBitsForDst(meta.dstKmNodeId);

                const uint64_t borrowEvents =
                    kms->GetRelayBorrowEventsForDst(meta.dstKmNodeId);

                NS_LOG_UNCOND("[A11-COLLECT-BORROW] node=" << node->GetId()
                    << " kmsAppNode=" << kms->GetNode()->GetId()
                    << " dstKm=" << meta.dstKmNodeId
                    << " borrowedBits=" << borrowedBits
                    << " reserveBelowThrBits=" << reserveBelowThrBits
                    << " servedBelowThrBits=" << servedBelowThrBits
                    << " borrowEvents=" << borrowEvents);

                g_relayBorrowedBitsByDstKm[meta.dstKmNodeId] += borrowedBits;
                g_relayReserveUsedBelowThrBitsByDstKm[meta.dstKmNodeId] += reserveBelowThrBits;
                g_relayServedWhileBelowThrBitsByDstKm[meta.dstKmNodeId] += servedBelowThrBits;
                g_relayBorrowEventsByDstKm[meta.dstKmNodeId] += borrowEvents;
            }
        }
    }

    for (const auto& kv : g_relayBorrowedBitsByDstKm)
    {
        const uint32_t dstKm = kv.first;
        NS_LOG_UNCOND("[A11-COLLECT-TOTAL] dstKm=" << dstKm
            << " borrowedBits=" << g_relayBorrowedBitsByDstKm[dstKm]
            << " reserveBelowThrBits=" << g_relayReserveUsedBelowThrBitsByDstKm[dstKm]
            << " servedBelowThrBits=" << g_relayServedWhileBelowThrBitsByDstKm[dstKm]
            << " borrowEvents=" << g_relayBorrowEventsByDstKm[dstKm]);
    }
}

static void
WritePerAppSummaryCsv(const std::string& outFile,
                      const std::string& scenario,
                      uint32_t encryptionType,
                      uint32_t authenticationType,
                      const std::string& loadTag,
                      uint32_t appRateToN6,
                      uint32_t appRateToN8,
                      uint32_t appRateToN10,
                      uint32_t totalOfferedRate,
                      uint32_t seed,
                      uint32_t rngRun)
{
    const auto appIds = CollectSenderAppIds();

    std::ofstream out(outFile.c_str(), std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "Cannot open per-app summary CSV: " << outFile << "\n";
        return;
    }

    out << std::fixed << std::setprecision(6);

    out
    << "scenario;encryptionType;authenticationType;loadTag;"
    << "appRateToN6;appRateToN8;appRateToN10;totalOfferedRate;"
    << "seed;rngRun;"
    << "appId;flowLabel;dstNodeId;dstKmNodeId;configuredRateBps;priority;"
    << "appDataPacketsSent;appDataBytesSent;appDataPacketsReceived;appDataBytesReceived;"
    << "missedSendCalls;offeredSendCalls;blockedRatio;availability;"
    << "appSigPacketsSent;appSigBytesSent;"
    << "appKmPacketsSent;appKmBytesSent;"
    << "servedKeyBits;relayBorrowedBits;reserveUsedBelowThrBits;servedWhileBelowThrBits;servedKeyBitsBelowThr;servedKeyBitsAboveThr;"
    << "belowThrShare;belowThrBorrowShare;borrowEventsCount;relayFlowDebtBits;remoteRelayUrgencyBits;"
    << "keyBitsPerSentDataBit;keyBitsPerReceivedDataBit\n";

    for (const auto& appId : appIds)
    {
        const auto appSent = GetPacketMapValue(m_dataAppSent, appId);
        const auto appRecv = GetPacketMapValue(m_dataAppReveived, appId);
        const auto sigSent = GetPacketMapValue(m_dataSigSent, appId);
        const auto kmSent  = GetPacketMapValue(m_dataKmSent, appId);

        const uint64_t missedSendCalls  = GetScalarMapValue(m_missedSendPacketCalls, appId);
        const uint64_t offeredSendCalls = appSent.first + missedSendCalls;

        const double blockedRatio =
            (offeredSendCalls > 0)
                ? static_cast<double>(missedSendCalls) / static_cast<double>(offeredSendCalls)
                : 0.0;

        const double availability =
            (offeredSendCalls > 0)
                ? static_cast<double>(appSent.first) / static_cast<double>(offeredSendCalls)
                : 0.0;

        const uint64_t servedKeyBits = SumServedKeyBitsForApp(appId);

        const AppFlowMeta meta = GetFlowMetaOrDefault(appId);

        const uint64_t relayBorrowedBits =
    (meta.dstKmNodeId > 0)
        ? g_relayBorrowedBitsByDstKm[meta.dstKmNodeId]
        : 0ull;

    const uint64_t reserveUsedBelowThrBits =
        (meta.dstKmNodeId > 0)
            ? g_relayReserveUsedBelowThrBitsByDstKm[meta.dstKmNodeId]
            : 0ull;

    const uint64_t servedWhileBelowThrBits =
        (meta.dstKmNodeId > 0)
            ? g_relayServedWhileBelowThrBitsByDstKm[meta.dstKmNodeId]
            : 0ull;

    // backward-compatible alias for existing analysis scripts
    const uint64_t servedKeyBitsBelowThr = servedWhileBelowThrBits;

        const uint64_t borrowEventsCount =
            (meta.dstKmNodeId > 0)
                ? g_relayBorrowEventsByDstKm[meta.dstKmNodeId]
                : 0ull;

        const uint64_t relayFlowDebtBits =
            (meta.dstKmNodeId > 0)
                ? g_relayFlowDebtBitsByDstKm[meta.dstKmNodeId]
                : 0ull;

        const uint64_t remoteRelayUrgencyBits =
            (meta.dstKmNodeId > 0)
                ? g_remoteRelayUrgencyBitsByDstKm[meta.dstKmNodeId]
                : 0ull;

        const uint64_t servedKeyBitsAboveThr =
            (servedKeyBits > servedKeyBitsBelowThr)
                ? (servedKeyBits - servedKeyBitsBelowThr)
                : 0ull;

        const double belowThrShare =
            (servedKeyBits > 0)
                ? static_cast<double>(servedKeyBitsBelowThr) / static_cast<double>(servedKeyBits)
                : 0.0;

        const double belowThrBorrowShare =
            (relayBorrowedBits > 0)
                ? static_cast<double>(servedKeyBitsBelowThr) / static_cast<double>(relayBorrowedBits)
                : 0.0;

        const double keyBitsPerSentDataBit =
            (appSent.second > 0)
                ? static_cast<double>(servedKeyBits) / (8.0 * static_cast<double>(appSent.second))
                : 0.0;

        const double keyBitsPerReceivedDataBit =
            (appRecv.second > 0)
                ? static_cast<double>(servedKeyBits) / (8.0 * static_cast<double>(appRecv.second))
                : 0.0;
        
        out
        << scenario << ';'
        << encryptionType << ';'
        << authenticationType << ';'
        << loadTag << ';'
        << appRateToN6 << ';'
        << appRateToN8 << ';'
        << appRateToN10 << ';'
        << totalOfferedRate << ';'
        << seed << ';'
        << rngRun << ';'
        << appId << ';'
        << meta.flowLabel << ';'
        << meta.dstNodeId << ';'
        << meta.dstKmNodeId << ';'
        << meta.configuredRateBps << ';'
        << meta.priority << ';'
        << appSent.first << ';'
        << appSent.second << ';'
        << appRecv.first << ';'
        << appRecv.second << ';'
        << missedSendCalls << ';'
        << offeredSendCalls << ';'
        << blockedRatio << ';'
        << availability << ';'
        << sigSent.first << ';'
        << sigSent.second << ';'
        << kmSent.first << ';'
        << kmSent.second << ';'
        << servedKeyBits << ';'
        << relayBorrowedBits << ';'
        << reserveUsedBelowThrBits << ';'
        << servedWhileBelowThrBits << ';'
        << servedKeyBitsBelowThr << ';'
        << servedKeyBitsAboveThr << ';'
        << belowThrShare << ';'
        << belowThrBorrowShare << ';'
        << borrowEventsCount << ';'
        << relayFlowDebtBits << ';'
        << remoteRelayUrgencyBits << ';'
        << keyBitsPerSentDataBit << ';'
        << keyBitsPerReceivedDataBit
        << '\n';
    }
}

static void
WriteCombinedRunSummaryCsv(const std::string& outFile,
                           const std::string& scenario,
                           uint32_t encryptionType,
                           uint32_t authenticationType,
                           const std::string& loadTag,
                           uint32_t appRateToN6,
                           uint32_t appRateToN8,
                           uint32_t appRateToN10,
                           uint32_t totalOfferedRate,
                           uint32_t seed,
                           uint32_t rngRun,
                           double simulationTime,
                           double appStartTime,
                           double appStopTime,
                           const std::string& aggCsvFile)
{
    auto qRow = ReadAggregateRowByType(aggCsvFile, "Q");
    auto sRow = ReadAggregateRowByType(aggCsvFile, "S");

    auto appSent = SumPacketMap(m_dataAppSent);
    auto appRecv = SumPacketMap(m_dataAppReveived);
    auto sigSent = SumPacketMap(m_dataSigSent);
    auto sigRecv = SumPacketMap(m_dataSigReceived);
    auto kmSent  = SumPacketMap(m_dataKmSent);
    auto kmRecv  = SumPacketMap(m_dataKmReceived);
    auto missed  = SumScalarMap(m_missedSendPacketCalls);

    const uint64_t appDataPacketsSent     = appSent.first;
    const uint64_t appDataBytesSent       = appSent.second;
    const uint64_t appDataPacketsReceived = appRecv.first;
    const uint64_t appDataBytesReceived   = appRecv.second;

    const uint64_t appSigPacketsSent      = sigSent.first;
    const uint64_t appSigBytesSent        = sigSent.second;
    const uint64_t appSigPacketsReceived  = sigRecv.first;
    const uint64_t appSigBytesReceived    = sigRecv.second;

    const uint64_t appKmPacketsSent       = kmSent.first;
    const uint64_t appKmBytesSent         = kmSent.second;
    const uint64_t appKmPacketsReceived   = kmRecv.first;
    const uint64_t appKmBytesReceived     = kmRecv.second;

    const uint64_t missedSendCalls        = missed;
    const uint64_t offeredSendCalls       = appDataPacketsSent + missedSendCalls;

    const double blockedRatio =
        (offeredSendCalls > 0)
            ? static_cast<double>(missedSendCalls) / static_cast<double>(offeredSendCalls)
            : 0.0;

    const double deliveryRatioPackets =
        (appDataPacketsSent > 0)
            ? static_cast<double>(appDataPacketsReceived) / static_cast<double>(appDataPacketsSent)
            : 0.0;

    const double deliveryRatioBytes =
        (appDataBytesSent > 0)
            ? static_cast<double>(appDataBytesReceived) / static_cast<double>(appDataBytesSent)
            : 0.0;

    const double activeAppTime = std::max(0.0, appStopTime - appStartTime);
    const double goodputBps =
        (activeAppTime > 0.0)
            ? (8.0 * static_cast<double>(appDataBytesReceived) / activeAppTime)
            : 0.0;

    const double qSimT = ToDoubleOr0(qRow, "simT");
    const double sSimT = ToDoubleOr0(sRow, "simT");

    const double qNBuffers = ToDoubleOr0(qRow, "nBuffers");
    const double sNBuffers = ToDoubleOr0(sRow, "nBuffers");

    const double qTimeBelowThr = ToDoubleOr0(qRow, "sumTimeBelowThr");
    const double sTimeBelowThr = ToDoubleOr0(sRow, "sumTimeBelowThr");

    const double qServeOutageTime = ToDoubleOr0(qRow, "sumServeOutageTimeTotal");
    const double sServeOutageTime = ToDoubleOr0(sRow, "sumServeOutageTimeTotal");

    const double qTimeBelowThrFrac =
        (qSimT > 0.0 && qNBuffers > 0.0) ? (qTimeBelowThr / (qSimT * qNBuffers)) : 0.0;

    const double sTimeBelowThrFrac =
        (sSimT > 0.0 && sNBuffers > 0.0) ? (sTimeBelowThr / (sSimT * sNBuffers)) : 0.0;

    const double qServeOutageTimeFrac =
        (qSimT > 0.0 && qNBuffers > 0.0) ? (qServeOutageTime / (qSimT * qNBuffers)) : 0.0;

    const double sServeOutageTimeFrac =
        (sSimT > 0.0 && sNBuffers > 0.0) ? (sServeOutageTime / (sSimT * sNBuffers)) : 0.0;

    const double qServeAllowedCount = ToDoubleOr0(qRow, "sumServeAllowedCount");
    const double qServeRefusedCount = ToDoubleOr0(qRow, "sumServeRefusedCount");
    const double sServeAllowedCount = ToDoubleOr0(sRow, "sumServeAllowedCount");
    const double sServeRefusedCount = ToDoubleOr0(sRow, "sumServeRefusedCount");

    const double qServeAllowedBits = ToDoubleOr0(qRow, "sumServeAllowedBits");
    const double qServeRefusedBits = ToDoubleOr0(qRow, "sumServeRefusedBits");
    const double sServeAllowedBits = ToDoubleOr0(sRow, "sumServeAllowedBits");
    const double sServeRefusedBits = ToDoubleOr0(sRow, "sumServeRefusedBits");

    const double qBlockRatioCount =
        ((qServeAllowedCount + qServeRefusedCount) > 0.0)
            ? qServeRefusedCount / (qServeAllowedCount + qServeRefusedCount)
            : 0.0;

    const double sBlockRatioCount =
        ((sServeAllowedCount + sServeRefusedCount) > 0.0)
            ? sServeRefusedCount / (sServeAllowedCount + sServeRefusedCount)
            : 0.0;

    const double qBlockRatioBits =
        ((qServeAllowedBits + qServeRefusedBits) > 0.0)
            ? qServeRefusedBits / (qServeAllowedBits + qServeRefusedBits)
            : 0.0;

    const double sBlockRatioBits =
        ((sServeAllowedBits + sServeRefusedBits) > 0.0)
            ? sServeRefusedBits / (sServeAllowedBits + sServeRefusedBits)
            : 0.0;

    // ---------------------------------------------------------------------
    // Sender-side QoS / fairness only
    // ---------------------------------------------------------------------
    const auto appIds = CollectSenderAppIds();

    std::vector<double> sentBytesPerApp;
    std::vector<double> availabilityPerApp;

    double appAvailabilityMin = appIds.empty() ? 0.0 : 1.0;
    double appBlockedRatioAcc = 0.0;
    uint64_t totalServedKeyBits = 0;

    for (const auto& appId : appIds)
    {
        const auto sent = GetPacketMapValue(m_dataAppSent, appId);
        const uint64_t missedApp = GetScalarMapValue(m_missedSendPacketCalls, appId);
        const uint64_t offeredApp = sent.first + missedApp;

        const double blockedRatioApp =
            (offeredApp > 0)
                ? static_cast<double>(missedApp) / static_cast<double>(offeredApp)
                : 0.0;

        const double availabilityApp =
            (offeredApp > 0)
                ? static_cast<double>(sent.first) / static_cast<double>(offeredApp)
                : 0.0;

        sentBytesPerApp.push_back(static_cast<double>(sent.second));
        availabilityPerApp.push_back(availabilityApp);

        appAvailabilityMin = std::min(appAvailabilityMin, availabilityApp);
        appBlockedRatioAcc += blockedRatioApp;

        totalServedKeyBits += SumServedKeyBitsForApp(appId);
    }

    const uint64_t nApplications = static_cast<uint64_t>(appIds.size());

    const double appSentBytesJain   = JainFairness(sentBytesPerApp);
    const double appAvailabilityJain = JainFairness(availabilityPerApp);
    const double appBlockedRatioMean =
        (nApplications > 0)
            ? (appBlockedRatioAcc / static_cast<double>(nApplications))
            : 0.0;

    const double keyBitsPerDeliveredDataBit =
        (appDataBytesReceived > 0)
            ? static_cast<double>(totalServedKeyBits) / (8.0 * static_cast<double>(appDataBytesReceived))
            : 0.0;

    std::ofstream out(outFile.c_str(), std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        std::cerr << "Cannot open run summary CSV: " << outFile << "\n";
        return;
    }

    out << std::fixed << std::setprecision(6);

    out
    << "scenario;encryptionType;authenticationType;loadTag;"
    << "appRateToN6;appRateToN8;appRateToN10;totalOfferedRate;"
    << "seed;rngRun;simTime;appStartTime;appStopTime;"
    << "appDataPacketsSent;appDataBytesSent;appDataPacketsReceived;appDataBytesReceived;"
    << "missedSendCalls;offeredSendCalls;blockedRatio;"
    << "deliveryRatioPackets;deliveryRatioBytes;goodputBps;"
    << "nApplications;appSentBytesJain;appAvailabilityJain;appAvailabilityMin;appBlockedRatioMean;"
    << "totalServedKeyBits;keyBitsPerDeliveredDataBit;"
    << "Q_timeBelowThrFrac;S_timeBelowThrFrac;Q_serveOutageTimeFrac;S_serveOutageTimeFrac;"
    << "Q_blockRatioCount;S_blockRatioCount;Q_blockRatioBits;S_blockRatioBits;"
    << "appSigPacketsSent;appSigBytesSent;appSigPacketsReceived;appSigBytesReceived;"
    << "appKmPacketsSent;appKmBytesSent;appKmPacketsReceived;appKmBytesReceived;"

    << "Q_nBuffers;Q_simT;Q_sumTimeBelowThr;Q_meanTimeBelowThr;"
    << "Q_sumDeficitArea;Q_meanDeficitArea;Q_sumBitsAdded;Q_sumBitsRemoved;"
    << "Q_sumOutageCount;Q_sumOutageTimeTotal;Q_maxOutageTime;"
    << "Q_sumServeOutageCount;Q_sumServeOutageTimeTotal;Q_maxServeOutageTime;"
    << "Q_kaiMeanWeighted;Q_kaiMaxMax;Q_headroomMeanPooled;Q_headroomStdPooled;"

    << "S_nBuffers;S_simT;S_sumTimeBelowThr;S_meanTimeBelowThr;"
    << "S_sumDeficitArea;S_meanDeficitArea;S_sumBitsAdded;S_sumBitsRemoved;"
    << "S_sumOutageCount;S_sumOutageTimeTotal;S_maxOutageTime;"
    << "S_sumServeOutageCount;S_sumServeOutageTimeTotal;S_maxServeOutageTime;"
    << "S_kaiMeanWeighted;S_kaiMaxMax;S_headroomMeanPooled;S_headroomStdPooled\n";

    out
    << scenario << ';'
    << encryptionType << ';'
    << authenticationType << ';'
    << loadTag << ';'
    << appRateToN6 << ';'
    << appRateToN8 << ';'
    << appRateToN10 << ';'
    << totalOfferedRate << ';'
    << seed << ';'
    << rngRun << ';'
    << simulationTime << ';'
    << appStartTime << ';'
    << appStopTime << ';'

    << appDataPacketsSent << ';'
    << appDataBytesSent << ';'
    << appDataPacketsReceived << ';'
    << appDataBytesReceived << ';'

    << missedSendCalls << ';'
    << offeredSendCalls << ';'
    << blockedRatio << ';'

    << deliveryRatioPackets << ';'
    << deliveryRatioBytes << ';'
    << goodputBps << ';'

    << nApplications << ';'
    << appSentBytesJain << ';'
    << appAvailabilityJain << ';'
    << appAvailabilityMin << ';'
    << appBlockedRatioMean << ';'
    << totalServedKeyBits << ';'
    << keyBitsPerDeliveredDataBit << ';'

    << qTimeBelowThrFrac << ';'
    << sTimeBelowThrFrac << ';'
    << qServeOutageTimeFrac << ';'
    << sServeOutageTimeFrac << ';'
    << qBlockRatioCount << ';'
    << sBlockRatioCount << ';'
    << qBlockRatioBits << ';'
    << sBlockRatioBits << ';'

    << appSigPacketsSent << ';'
    << appSigBytesSent << ';'
    << appSigPacketsReceived << ';'
    << appSigBytesReceived << ';'

    << appKmPacketsSent << ';'
    << appKmBytesSent << ';'
    << appKmPacketsReceived << ';'
    << appKmBytesReceived << ';'

    << GetOr0(qRow, "nBuffers") << ';'
    << GetOr0(qRow, "simT") << ';'
    << GetOr0(qRow, "sumTimeBelowThr") << ';'
    << GetOr0(qRow, "meanTimeBelowThr") << ';'
    << GetOr0(qRow, "sumDeficitArea") << ';'
    << GetOr0(qRow, "meanDeficitArea") << ';'
    << GetOr0(qRow, "sumBitsAdded") << ';'
    << GetOr0(qRow, "sumBitsRemoved") << ';'
    << GetOr0(qRow, "sumOutageCount") << ';'
    << GetOr0(qRow, "sumOutageTimeTotal") << ';'
    << GetOr0(qRow, "maxOutageTime") << ';'
    << GetOr0(qRow, "sumServeOutageCount") << ';'
    << GetOr0(qRow, "sumServeOutageTimeTotal") << ';'
    << GetOr0(qRow, "maxServeOutageTime") << ';'
    << GetOr0(qRow, "kaiMeanWeighted") << ';'
    << GetOr0(qRow, "kaiMaxMax") << ';'
    << GetOr0(qRow, "headroomMeanPooled") << ';'
    << GetOr0(qRow, "headroomStdPooled") << ';'

    << GetOr0(sRow, "nBuffers") << ';'
    << GetOr0(sRow, "simT") << ';'
    << GetOr0(sRow, "sumTimeBelowThr") << ';'
    << GetOr0(sRow, "meanTimeBelowThr") << ';'
    << GetOr0(sRow, "sumDeficitArea") << ';'
    << GetOr0(sRow, "meanDeficitArea") << ';'
    << GetOr0(sRow, "sumBitsAdded") << ';'
    << GetOr0(sRow, "sumBitsRemoved") << ';'
    << GetOr0(sRow, "sumOutageCount") << ';'
    << GetOr0(sRow, "sumOutageTimeTotal") << ';'
    << GetOr0(sRow, "maxOutageTime") << ';'
    << GetOr0(sRow, "sumServeOutageCount") << ';'
    << GetOr0(sRow, "sumServeOutageTimeTotal") << ';'
    << GetOr0(sRow, "maxServeOutageTime") << ';'
    << GetOr0(sRow, "kaiMeanWeighted") << ';'
    << GetOr0(sRow, "kaiMaxMax") << ';'
    << GetOr0(sRow, "headroomMeanPooled") << ';'
    << GetOr0(sRow, "headroomStdPooled")
    << "\n";
}
/////////////////////////////////////////////////



//////////////////////////////////6.1.26//////////////////////////////////////
//#include <cctype>   // přidej k includes nahoře (kvůli std::isdigit)

// ---- Buffer trace CSV outputs ----
static std::ofstream g_bufMq;
static std::ofstream g_bufThr;
static std::ofstream g_bufCap;
static std::ofstream g_bufKai;
static std::ofstream g_bufEwma;
static std::ofstream g_bufServe;

static std::ofstream g_sbufMq;
static std::ofstream g_sbufThr;
static std::ofstream g_sbufCap;
static std::ofstream g_sbufKai;
static std::ofstream g_sbufEwma;

static std::string CsvEscape(const std::string &s)
{
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char c : s)
    {
        if (c == '"') out += "\"\"";
        else out.push_back(c);
    }
    out.push_back('"');
    return out;
}

static int ExtractIndex(const std::string& ctx, const std::string& token)
{
    auto p = ctx.find(token);
    if (p == std::string::npos) return -1;
    p += token.size();
    size_t e = p;
    while (e < ctx.size() && std::isdigit(static_cast<unsigned char>(ctx[e]))) ++e;
    if (e == p) return -1;
    return std::stoi(ctx.substr(p, e - p));
}

static void ParseCtx(const std::string& ctx, int& nodeId, int& appId, int& bufIdx)
{
    nodeId = ExtractIndex(ctx, "/NodeList/");
    if (nodeId < 0) nodeId = ExtractIndex(ctx, "NodeList/");

    appId  = ExtractIndex(ctx, "/ApplicationList/");
    if (appId < 0) appId = ExtractIndex(ctx, "ApplicationList/");

    bufIdx = ExtractIndex(ctx, "/BufferList/");
    if (bufIdx < 0) bufIdx = ExtractIndex(ctx, "BufferList/");
}

static void OpenBufferTraceFiles(const std::string& prefix)
{
    std::filesystem::create_directories("results");

    g_bufMq.open  ("results/" + prefix + "_Mq.csv",   std::ios::out | std::ios::trunc);
    g_bufThr.open ("results/" + prefix + "_Mthr.csv", std::ios::out | std::ios::trunc);
    g_bufCap.open ("results/" + prefix + "_Mcap.csv", std::ios::out | std::ios::trunc);
    g_bufKai.open ("results/" + prefix + "_Kai.csv",  std::ios::out | std::ios::trunc);
    g_bufEwma.open("results/" + prefix + "_Ewma.csv", std::ios::out | std::ios::trunc);
    g_bufServe.open("results/" + prefix + "_ServeDecision.csv", std::ios::out | std::ios::trunc);

    g_bufMq   << "tSec;nodeId;appId;bufIdx;levelBits;ctx\n";
    g_bufThr  << "tSec;nodeId;appId;bufIdx;thrBits;ctx\n";
    g_bufCap  << "tSec;nodeId;appId;bufIdx;capBits;ctx\n";
    g_bufKai  << "tSec;nodeId;appId;bufIdx;kai;ctx\n";
    g_bufEwma << "tSec;nodeId;appId;bufIdx;ewmaDelta;ctx\n";
    g_bufServe<< "tSec;nodeId;appId;bufIdx;allowed;bitsRequested;levelBits;thrBits;ctx\n";
}

static void OpenSBufferTraceFiles(const std::string& prefix)
{
    std::filesystem::create_directories("results");

    g_sbufMq.open  ("results/" + prefix + "_Mq.csv",   std::ios::out | std::ios::trunc);
    g_sbufThr.open ("results/" + prefix + "_Mthr.csv", std::ios::out | std::ios::trunc);
    g_sbufCap.open ("results/" + prefix + "_Mcap.csv", std::ios::out | std::ios::trunc);
    g_sbufKai.open ("results/" + prefix + "_Kai.csv",  std::ios::out | std::ios::trunc);
    g_sbufEwma.open("results/" + prefix + "_Ewma.csv", std::ios::out | std::ios::trunc);

    g_sbufMq   << "tSec;nodeId;appId;bufIdx;levelBits;ctx\n";
    g_sbufThr  << "tSec;nodeId;appId;bufIdx;thrBits;ctx\n";
    g_sbufCap  << "tSec;nodeId;appId;bufIdx;capBits;ctx\n";
    g_sbufKai  << "tSec;nodeId;appId;bufIdx;kai;ctx\n";
    g_sbufEwma << "tSec;nodeId;appId;bufIdx;ewmaDelta;ctx\n";
}

static void CloseBufferTraceFiles()
{
    if (g_bufMq.is_open()) g_bufMq.close();
    if (g_bufThr.is_open()) g_bufThr.close();
    if (g_bufCap.is_open()) g_bufCap.close();
    if (g_bufKai.is_open()) g_bufKai.close();
    if (g_bufEwma.is_open()) g_bufEwma.close();
    if (g_bufServe.is_open()) g_bufServe.close();
}

static void CloseSBufferTraceFiles()
{
    if (g_sbufMq.is_open()) g_sbufMq.close();
    if (g_sbufThr.is_open()) g_sbufThr.close();
    if (g_sbufCap.is_open()) g_sbufCap.close();
    if (g_sbufKai.is_open()) g_sbufKai.close();
    if (g_sbufEwma.is_open()) g_sbufEwma.close();
}

// ---- Callbacks ----
static void OnCurrentCtx(std::string ctx, uint32_t levelBits)
{
    if (!g_bufMq.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufMq << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
            << levelBits << ";" << CsvEscape(ctx) << "\n";
}

static void OnThresholdCtx(std::string ctx, uint32_t thrBits)
{
    if (!g_bufThr.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufThr << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
             << thrBits << ";" << CsvEscape(ctx) << "\n";
}

static void OnCapCtx(std::string ctx, uint32_t capBits)
{
    if (!g_bufCap.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufCap << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
             << capBits << ";" << CsvEscape(ctx) << "\n";
}

static void OnKaiCtx(std::string ctx, double kai)
{
    if (!g_bufKai.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufKai << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
             << kai << ";" << CsvEscape(ctx) << "\n";
}

static void OnEwmaCtx(std::string ctx, double ewmaDelta)
{
    if (!g_bufEwma.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufEwma << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
              << ewmaDelta << ";" << CsvEscape(ctx) << "\n";
}

static void OnSCurrentCtx(std::string ctx, uint32_t levelBits)
{
    if (!g_sbufMq.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufMq << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
             << levelBits << ";" << CsvEscape(ctx) << "\n";
}

static void OnSThresholdCtx(std::string ctx, uint32_t thrBits)
{
    if (!g_sbufThr.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufThr << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
              << thrBits << ";" << CsvEscape(ctx) << "\n";
}

static void OnSCapCtx(std::string ctx, uint32_t capBits)
{
    if (!g_sbufCap.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufCap << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
              << capBits << ";" << CsvEscape(ctx) << "\n";
}

static void OnSKaiCtx(std::string ctx, double kai)
{
    if (!g_sbufKai.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufKai << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
              << kai << ";" << CsvEscape(ctx) << "\n";
}

static void OnSEwmaCtx(std::string ctx, double ewmaDelta)
{
    if (!g_sbufEwma.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufEwma << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
               << ewmaDelta << ";" << CsvEscape(ctx) << "\n";
}

static void OnServeDecisionCtx(std::string ctx, bool allowed,
                              uint32_t bitsRequested, uint32_t levelBits, uint32_t thrBits)
{
    if (!g_bufServe.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufServe << Simulator::Now().GetSeconds() << ";" << n << ";" << a << ";" << b << ";"
               << (allowed ? 1 : 0) << ";"
               << bitsRequested << ";" << levelBits << ";" << thrBits << ";"
               << CsvEscape(ctx) << "\n";
}


//////////////////////////////////////////////////////////////////////////////


/*static void OnThresholdCtx(std::string ctx, uint32_t thr)
{
  std::cout << std::fixed
            << Simulator::Now().GetSeconds()
            << "s  THRESHOLD=" << thr
            << "  ctx=" << ctx << std::endl;
}*/

// Defaulty z modelu: maska 12°, saturace 20 kbps
static const double kEminDeg   = 12.0;
static const double kSmaxKbps  = 20.0;

// Periodická aktualizace SKR dle slant-range a elevace
static void
StepKeyRateDynamic(Ptr<QKDKeyManagerSystemApplication> app,
                   Ptr<Node> gs, Ptr<Node> leo,
                   double eminDeg = kEminDeg,
                   double smaxKbps = kSmaxKbps)
{
  // Pozice GS a satelitu
  Vector rGS  = gs->GetObject<MobilityModel>()->GetPosition();
  Vector rSAT = leo->GetObject<MobilityModel>()->GetPosition();

  // Slant range [km]
  const double dx = rSAT.x - rGS.x;
  const double dy = rSAT.y - rGS.y;
  const double dz = rSAT.z - rGS.z;
  const double d_km = std::sqrt(dx*dx + dy*dy + dz*dz) / 1000.0;

  // Elevace [deg] přes lokální „up“ = rGS/|rGS| (s ošetřením numeriky)
  const double upx=rGS.x, upy=rGS.y, upz=rGS.z;
  const double upn = std::sqrt(upx*upx + upy*upy + upz*upz);
  const double ln  = std::sqrt(dx*dx + dy*dy + dz*dz);
  double arg = (dx*upx + dy*upy + dz*upz) / (ln*upn);
  if (arg >  1.0) arg =  1.0;
  if (arg < -1.0) arg = -1.0;
  const double el_deg = std::asin(arg) * 180.0 / M_PI;

  // SKR(d) [kbps] s elev. maskou a saturací (piecewise expo fit)
  double skr_kbps = 0.0;
  if (el_deg >= eminDeg) {
    skr_kbps = (d_km <= 1000.0)
        ? (12.6 * std::exp(-0.0029518130396 * (d_km - 500.0)))
        : ( 2.88 * std::exp(-0.0015686159179 * (d_km - 1000.0)));
    if (skr_kbps > smaxKbps) skr_kbps = smaxKbps;
  }

  const uint64_t skr_bps = (uint64_t) std::llround(skr_kbps * 1000.0);

  // Nastav rychlost generace klíče v aplikaci (pojmenování atributu si případně uprav)
  app->SetAttribute("KeyRate", DataRateValue(DataRate(skr_bps)));

  // Další krok za 1 s
  Simulator::Schedule(Seconds(1.0), &StepKeyRateDynamic, app, gs, leo, eminDeg, smaxKbps);
}

/*
static void
ApplyScenarioDefaults(const std::string& scenario,
                      uint32_t qMin, uint32_t qThr, uint32_t qCap,
                      uint32_t sMin, uint32_t sThr, uint32_t sCap)
{
    // ---------------- QBuffer base ----------------
    Config::SetDefault("ns3::QBuffer::Threshold",        UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",  UintegerValue(qCap));

    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(false));
    //Config::SetDefault("ns3::QBuffer::EwmaAlpha",              DoubleValue(0.10));

    // Parametry regulace (aby byl vidět rozdíl)
    //Config::SetDefault("ns3::QBuffer::AdaptStepBits",             UintegerValue(2048));
    Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction",  UintegerValue(2));

    // enforcement (blokování pod threshold)
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));

    // ---------------- SBuffer base ----------------
    Config::SetDefault("ns3::SBuffer::SMinimal",         UintegerValue(sMin));
    Config::SetDefault("ns3::SBuffer::SThreshold",       UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SMaxThresholdCap", UintegerValue(sCap));

    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));

    // ================= Scenarios =================

    if (scenario == "A0") {
        // A0: fixed threshold + blocking (static threshold baseline)
        Config::SetDefault("ns3::QBuffer::Threshold",             UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",       UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",      BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",             BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",            BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",            UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    }
    else if (scenario == "A1") {
        // KAI, NO EWMA (rychlejší / "citlivější")
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(false));

        // aby byl rozdíl vidět: A1 agresivnější
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(2));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(1024));

        Config::SetDefault("ns3::QBuffer::KaiLow", DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::KaiHigh", DoubleValue(0.85));  ///

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false)); // typicky u tebe
    }
    else if (scenario == "A2") {
        // KAI + EWMA (vyhlazenější, stabilnější)
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EwmaAlpha",              DoubleValue(0.25));

        // aby byl rozdíl vidět: A2 konzervativnější
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(3));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(1024));

        Config::SetDefault("ns3::QBuffer::KaiLow", DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::KaiHigh", DoubleValue(0.85));  ///

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
    }
    else if (scenario == "A3") {
        // No-threshold demo: thr=min, no block
        Config::SetDefault("ns3::QBuffer::Threshold",         UintegerValue(qMin));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",  BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",         BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",        BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",            UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold", BooleanValue(false));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    }
}*/

static void
ApplyRelayFlowProfilesToAllKms(const NodeContainer& n,
                               uint32_t appRateToN6,
                               uint32_t appRateToN8,
                               uint32_t appRateToN10,
                               uint32_t relayPrioToN6,
                               uint32_t relayPrioToN8,
                               uint32_t relayPrioToN10)
{
    // IMPORTANT:
    // Relay QoS profiles must be indexed by remote KM node IDs (dstKmNodeId),
    // not by endpoint QKD node IDs.
    //
    // In this topology:
    //   destination n6  -> site D -> KM node 7
    //   destination n8  -> site E -> KM node 9
    //   destination n10 -> site F -> KM node 11

    const uint32_t kmDstForN6  = 7;
    const uint32_t kmDstForN8  = 9;
    const uint32_t kmDstForN10 = 11;

    for (uint32_t ni = 0; ni < n.GetN(); ++ni)
    {
        Ptr<Node> node = n.Get(ni);

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            kms->SetRelayFlowProfile(kmDstForN6,  appRateToN6,  relayPrioToN6);
            kms->SetRelayFlowProfile(kmDstForN8,  appRateToN8,  relayPrioToN8);
            kms->SetRelayFlowProfile(kmDstForN10, appRateToN10, relayPrioToN10);
        }
    }
}

static void
ApplyScenarioDefaults(const std::string& scenario,
                      uint32_t qMin, uint32_t qThr, uint32_t qCap,
                      uint32_t sMin, uint32_t sThr, uint32_t sCap,
                      uint32_t relayBorrowPolicy,
                      double relayBorrowBudgetFrac,
                      uint32_t relayBorrowBatchCapBits,
                      double relayHybridRateWeight,
                      double relayHybridPriorityWeight,
                      bool enableDominantFlowGuard,
                      double relayDominantGuardFrac,
                      double relayBorrowCooldownSec,
                      bool relayPriorityTieBreakerOnly,
                      double relayPriorityTieBreakWeight,
                      bool enableAsymmetryTrigger,
                      double relayAsymmetryMinDeficitFrac,
                      double relayAsymmetryMinRatio,
                      uint32_t relayAsymmetryMinGapBits,
                      double relayRecentBorrowWindowSec,
                      double relayRecentBorrowShareCap,
                      double relayDominantPenaltyFrac,
                      double relayFeederBorrowCooldownSec,
                      bool enableRelayFixedWinnerDebug,
                      uint32_t relayFixedWinnerDst)
{
    // ---------------- QBuffer base ----------------
    Config::SetDefault("ns3::QBuffer::Threshold",        UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",  UintegerValue(qCap));

    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction",  UintegerValue(2));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));

    // NEW: relay-aware defaults
    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    // ---------------- SBuffer base ----------------
    Config::SetDefault("ns3::SBuffer::SMinimal",         UintegerValue(sMin));
    Config::SetDefault("ns3::SBuffer::SThreshold",       UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SMaxThresholdCap", UintegerValue(sCap));

    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));

    // ---------------- KMS base ----------------
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                       BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                   BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                    DoubleValue(0.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(0.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                    DoubleValue(0.05));


    /*Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                   BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                    DoubleValue(0.30));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                    DoubleValue(1.25));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                    DoubleValue(1.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                    DoubleValue(0.60));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                    DoubleValue(0.20));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(0.0));*/

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                   BooleanValue(enableAsymmetryTrigger));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                    DoubleValue(relayAsymmetryMinDeficitFrac));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                    DoubleValue(relayAsymmetryMinRatio));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                    UintegerValue(relayAsymmetryMinGapBits));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                    DoubleValue(relayRecentBorrowWindowSec));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                    DoubleValue(relayRecentBorrowShareCap));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                    DoubleValue(relayDominantPenaltyFrac));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(relayFeederBorrowCooldownSec));

    /////////////////// KSM - distrib
    /////////////////// KSM - distrib
    // Base defaults: OFF for all scenarios unless explicitly enabled in a scenario branch.
    // This keeps A0/A7/A8 clean and lets A9 be the new starvation-aware variant.
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt", BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtGainFrac", DoubleValue(0.05));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtWeightFrac", DoubleValue(0.10));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtCapBits", UintegerValue(1048576));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange", BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyWeightFrac", DoubleValue(0.10));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyCapBits", UintegerValue(1048576));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyTtlSec", DoubleValue(1000.0));

    // ================= Scenarios =================

    if (scenario == "A0") {
        // A0: fixed threshold + blocking (static threshold baseline)
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",              UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayWinnerOverlay",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayContentionEpoch",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableEmergencyPulseBorrow",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                        BooleanValue(false));
    }
    else if (scenario == "A1") {
        // KAI, NO EWMA
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(2));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(1024));

        Config::SetDefault("ns3::QBuffer::KaiLow",  DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::KaiHigh", DoubleValue(0.85));

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
    }
    else if (scenario == "A2") {
        // KAI + EWMA
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EwmaAlpha",               DoubleValue(0.25));

        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(3));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(1024));

        Config::SetDefault("ns3::QBuffer::KaiLow",  DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::KaiHigh", DoubleValue(0.85));

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
    }
    else if (scenario == "A3") {
        // No-threshold demo
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qMin));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",              UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold", BooleanValue(false));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    }
    else if (scenario == "A4") {
        // A4 = A2 + relay-aware feeder fill
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EwmaAlpha",               DoubleValue(0.25));

        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(3));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(1024));

        Config::SetDefault("ns3::QBuffer::KaiLow",  DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::KaiHigh", DoubleValue(0.85));

        // A4b: guarded relay-aware extension
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));

        // Stricter relay feed gate: QBuffer may help relay feeder,
        // but only slightly below Mthr and with a larger hard reserve.
        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",        DoubleValue(0.80));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits", UintegerValue(8192));

        // SBuffer stays soft for now
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
    }
    else if (scenario == "A5S") {
        // A5S = guarded relay borrowing, but with STATIC threshold
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(enableDominantFlowGuard));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(relayPriorityTieBreakerOnly));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));
    }
    else if (scenario == "A6") {
        // A6: static threshold + corrected dominant guard v2
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(relayPriorityTieBreakerOnly));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(relayDominantPenaltyFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(relayFeederBorrowCooldownSec));
    }
    else if (scenario == "A7") {
        // A7: A6 + asymmetry trigger
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(relayPriorityTieBreakerOnly));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(relayDominantPenaltyFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(relayFeederBorrowCooldownSec));
    }
    else if (scenario == "A8") {
        // A8: A7 + cooldown stabilization
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(relayPriorityTieBreakerOnly));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(relayDominantPenaltyFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(relayFeederBorrowCooldownSec));
    }

    else if (scenario == "A9_old") {
        // A8: A7 + cooldown stabilization
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.50));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(false)); //////////////////////////////
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(relayPriorityTieBreakerOnly));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                DoubleValue(0.60));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(relayFeederBorrowCooldownSec));

                        ///
        // A9 = A8 + starvation-aware local debt + shared remote urgency (tuned)
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtGainFrac",
                        DoubleValue(0.05));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtCapBits",
                        UintegerValue(1048576));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyWeightFrac",
                        DoubleValue(0.10)); //0.10
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyCapBits",
                        UintegerValue(1048576));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyTtlSec",
                        DoubleValue(5.0));
    }

    else if (scenario == "A9") {
        // New simplified A9:
        // - above threshold: behaviour close to A0
        // - below threshold: guarded borrowing only for one winner branch
        // - winner = deficit + mild distance/priority bias + starvation bonus
        // - NO distributed urgency, NO debt bonus, NO dominant/asymmetry guards

        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        // Keep the same guarded relay window as in the recent chain tests
        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.50));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        // Core A9 behaviour
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));

        // Keep guarded borrow budget controls
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(relayFeederBorrowCooldownSec));

        // Explicitly DISABLE old A8/A9 side-heuristics
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(relayDominantPenaltyFrac));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        // IMPORTANT: distributed debt / urgency must stay OFF in the new simplified A9
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtGainFrac",
                        DoubleValue(0.05));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtCapBits",
                        UintegerValue(1048576));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyCapBits",
                        UintegerValue(1048576));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyTtlSec",
                        DoubleValue(1000.0));
        }

            else if (scenario == "A10") {
        // A10:
        // - above threshold: behave like A0
        // - once feeder QBuffer hits threshold, allow guarded relay borrowing
        // - choose one RANDOM eligible relay flow and help only that one
        // - testing scenario: no debt, no urgency, no dominant/asymmetry heuristics

        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        // guarded relay window stays available, but only below threshold
        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.50));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        // Core A10 behaviour
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                        BooleanValue(true));

        // no score shaping in A10
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(false));

        // keep guarded budget machinery
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(relayBorrowCooldownSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(relayFeederBorrowCooldownSec));

        // explicitly OFF
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(relayDominantPenaltyFrac));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtGainFrac",
                        DoubleValue(0.05));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtCapBits",
                        UintegerValue(1048576));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyCapBits",
                        UintegerValue(1048576));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyTtlSec",
                        DoubleValue(5.0));
    }

    else if (scenario == "A11") {
    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));
}


else if (scenario == "A12")
{
    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // core A11 winner protection stays on
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));

    // A12 extension
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareBatchBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareCooldownSec",
                    DoubleValue(10.0));
}

else if (scenario == "A13")
{
    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // keep A11 winner protection
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));

    // A13 = sparse emergency pulse only
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(10240));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));

    // keep old guarded-borrow defaults conservative
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));

    // IMPORTANT: disable A12 sharing
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareBatchBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareCooldownSec",
                    DoubleValue(10.0));
}


else if (scenario == "A14")
{
    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));

    // A14 = one-shot rescue per depletion episode
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(10240));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(10240));

    // conservative defaults
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));

    // no A12 sharing here
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareBatchBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareCooldownSec",
                    DoubleValue(10.0));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                UintegerValue(2));
}

else if (scenario == "A15")
{
    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // keep fixed-winner routing logic
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));

    // A15 = preventive pre-positioning above protected headroom
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPrepositionBandBits",
                    UintegerValue(20480));

    // one pulse size + one episode latch
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(10240));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(10240));

    // keep reactive guarded borrow conservative / effectively unused under A15
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(4096));

    // IMPORTANT: disable A12 sharing
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareBatchBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareCooldownSec",
                    DoubleValue(10.0));
}

else if (scenario == "A16")
{
    // A16:
    // - zachovej statické threshold chování jako A0
    // - vypni A12/A14/A15 speciální borrow/preposition mechaniky
    // - zapni jen fixed-winner marker pro winner-first wake ordering
    //   po local fill v ProcessFillResponse()

    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // keep everything else conservative / OFF
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    // explicitly disable A12/A14/A15 extras
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareBatchBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::A12SecondaryShareCooldownSec",
                    DoubleValue(10.0));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                    UintegerValue(2));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPrepositionBandBits",
                    UintegerValue(0));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));

    // A16 switch:
    // fixed winner is used only for winner-first wake ordering after fill
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableEmergencyPulseBorrow",
                BooleanValue(true));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(4096));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(0));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(4096));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                    UintegerValue(2));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(true));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));
}

else if (scenario == "A17")
{
    // A17:
    // - statický threshold jako A0/A16
    // - už ne fixed destination winner
    // - protected winner se vybírá lokálně per nextHop
    // - continuity řeší existing winner lease

    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // Core A17 switches:
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayWinnerLeaseSec",
                    DoubleValue(12.0));

    // keep the rest conservative for first A17 validation
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableEmergencyPulseBorrow",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                    UintegerValue(2));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(4.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));

    // A17 must NOT use fixed-destination debug winner
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(0));
}

else if (scenario == "A18old")
{
    // A18:
    // - static threshold as A0/A16/A17
    // - no fixed global winner
    // - local winner is selected only on feeder-local contention epoch
    // - score = relay deficit + path-vulnerability proxy (priority)
    // - hysteresis = contention enter/exit bands + existing local winner lease

    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // Core A18 switches:
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(true));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayContentionEpoch",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayContentionEnterBandBits",
                    UintegerValue(10240));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayContentionExitBandBits",
                    UintegerValue(20480));

    // No fixed manual winner:
    /*Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(0));*/

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                BooleanValue(enableRelayFixedWinnerDebug));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                UintegerValue(relayFixedWinnerDst));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                DoubleValue(10.0));

    // keep remaining mechanisms conservative
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayStarvationBonusBitsPerSec",
                    UintegerValue(512));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayStarvationBonusCapBits",
                    UintegerValue(8192));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentHelpPenaltyFrac",
                    DoubleValue(0.55));
    //Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
    //                BooleanValue(true));
    //Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
    //                BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));

    // conservative pulsed assistance:
    // help only in smaller pulses, with larger spacing,
    // so far flow gets protected but near/mid are not over-punished.
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableEmergencyPulseBorrow",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(512));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(2048));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(20.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                    UintegerValue(4));


    ///////////
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                    DoubleValue(0.50));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                    DoubleValue(0.60));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                    DoubleValue(0.20));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                    DoubleValue(0.25));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                    DoubleValue(1.15));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                    UintegerValue(4096));



    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayDistanceBias",
                BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDistanceBiasFrac",
                    DoubleValue(0.90));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDistanceBonusCapBits",
                    UintegerValue(32768));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayScoreDebugLog",
                    BooleanValue(true));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayWinnerOverlay",
                BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::PeriodicRelayWinnerPeriodSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayWinnerLeaseSec",
                    DoubleValue(10.0));
}

else if (scenario == "A18")
{
    // Clean A18:
    // - A0 baseline for QBuffer / SBuffer
    // - relay path enabled
    // - once per period, one feeder-local flow gets a single borrow ticket
    // - only that flow may go below qThr
    // - after successful commit, qLevelAfter becomes new qThr
    // - no overlay lease, no emergency pulse, no fairness side-mechanisms

    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // Core relay plumbing on
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));

    // Clean ticket mode on
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayBorrowTicket",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::PeriodicRelayBorrowTicketPeriodSec",
                    DoubleValue(10.0));

    // Old overlay / lease off
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayWinnerOverlay",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayWinnerLeaseSec",
                    DoubleValue(0.0));

    // optional manual pinning of the helped branch
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                BooleanValue(enableRelayFixedWinnerDebug));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                UintegerValue(relayFixedWinnerDst));

    // keep other mechanisms off
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayContentionEpoch",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableEmergencyPulseBorrow",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayDistanceBias",
                    BooleanValue(false));

    // cooldown:
    // feeder cooldown also doubles as manual-threshold hold time after commit
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(0.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayScoreDebugLog",
                    BooleanValue(true));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPathTargetPropagation",
                   BooleanValue(true));


    ///
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRateAwareBaseScore",
                BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBaseDeficitWeightFrac",
                    DoubleValue(0.65));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBaseRateWeightFrac",
                    DoubleValue(0.35));
}


else if (scenario == "A19")
{
    // Final source-guided borrow-only mode:
    // - A0 baseline above threshold
    // - borrow below qThr allowed only for winner
    // - winner is source-guided (equation), transported via recommendation
    // - periodic ticket is kept only as the per-feeder borrow admission vehicle
    // - no overlay lease, no service-owner blocking above threshold

    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    // baseline relay plumbing
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));

    // borrow-only mode
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                    BooleanValue(true));

    // keep ticket as the once-per-period borrow admission carrier
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayBorrowTicket",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::PeriodicRelayBorrowTicketPeriodSec",
                    DoubleValue(10.0));

    // source-guided recommendation
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerRecommendation",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerDebugLog",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceWinnerStrictMode",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceWinnerPeriodSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceWinnerValiditySec",
                    DoubleValue(12.0));

    // no old overlay / no old lease
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayWinnerOverlay",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayWinnerLeaseSec",
                    DoubleValue(0.0));

    // do not use old contention-epoch winner machinery for final mode
    // ticket + source recommendation will drive the winner
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayContentionEpoch",
                    BooleanValue(false));

    // no old side mechanisms
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));

    // keep the selection score readable and deterministic
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPriorityBias",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRateAwareBaseScore",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayDistanceBias",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayScoreDebugLog",
                    BooleanValue(true));

    // optional manual debug pin
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(enableRelayFixedWinnerDebug));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));

    // borrow geometry
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                    UintegerValue(2));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(4.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));
}


else if (scenario == "A20")
{
    // V1 / MVP:
    // - above threshold behaves like A0
    // - only one source-coordinated borrow path transaction at a time
    // - winner chosen by equation on source
    // - borrow propagates hop-by-hop along the whole winner path
    // - no automatic threshold return

    Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

    Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                    BooleanValue(true));

    // V1 path-consistent propagation
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPathTargetPropagation",
                    BooleanValue(true));

    // use ticket only as the admission carrier for ONE path transaction
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayBorrowTicket",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::PeriodicRelayBorrowTicketPeriodSec",
                    DoubleValue(10.0));

    // source-driven recommendation
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerRecommendation",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerDebugLog",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceWinnerStrictMode",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceWinnerPeriodSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceWinnerValiditySec",
                    DoubleValue(12.0));

    // no old overlay/service owner modes
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayWinnerOverlay",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayWinnerLeaseSec",
                    DoubleValue(0.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayContentionEpoch",
                    BooleanValue(false));

    // keep the winner equation readable
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPriorityBias",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRateAwareBaseScore",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayDistanceBias",
                    BooleanValue(true));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayScoreDebugLog",
                    BooleanValue(true));

    // path-transaction MVP: keep side mechanisms off
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableA12SecondaryRelayShare",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPreventivePreposition",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                    BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                    BooleanValue(false));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                    UintegerValue(0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                    UintegerValue(4096));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                    UintegerValue(2));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                    DoubleValue(10.0));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                    DoubleValue(4.0));
    /*Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(10240));*/

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                    UintegerValue(relayBorrowBatchCapBits));

    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                    BooleanValue(enableRelayFixedWinnerDebug));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                    UintegerValue(relayFixedWinnerDst));
}

    /*else if (scenario == "A11_old") {
        // A11:
        // - above threshold: behave like A0
        // - once feeder QBuffer hits threshold, allow guarded relay borrowing
        // - choose one RANDOM eligible relay flow locally on the bottlenecked feeder
        // - after successful guarded borrow, keep a short feeder-local winner lease
        //   so that the borrowed relay-help is not immediately consumed by another flow

        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",           DoubleValue(0.50));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits",    UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        // Core A11 behaviour
        // Core A11 behaviour (debug version):
        // - above threshold: behave like A10/A0
        // - below threshold: guarded borrow only for one fixed winner flow
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                        BooleanValue(true));

                // Soft winner preference:
        // - above threshold: keep A0-like behaviour
        // - below threshold: choose one winner locally, but only softly
        // - far flow should be preferred, not monopolistic

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayRandomSelection",
                        BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                        BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                        BooleanValue(true));

        // IMPORTANT: production value, not debug monopoly
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayWinnerLeaseSec",
                        DoubleValue(0.35));

        // For final A11 keep fixed-winner debug OFF
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFixedWinnerDebug",
                        BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFixedWinnerDst",
                        UintegerValue(relayFixedWinnerDst));

        // Mild starvation compensation so near/mid do not collapse
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFairness",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayStarvationBonusBitsPerSec",
                        UintegerValue(256));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayStarvationBonusCapBits",
                        UintegerValue(4096));

        // Keep guarded budget controls
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowPolicy",
                        UintegerValue(relayBorrowPolicy));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBudgetFrac",
                        DoubleValue(relayBorrowBudgetFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                        UintegerValue(relayBorrowBatchCapBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridRateWeight",
                        DoubleValue(relayHybridRateWeight));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayHybridPriorityWeight",
                        DoubleValue(relayHybridPriorityWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                        DoubleValue(0.00));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                        DoubleValue(0.10));

        // Protect near/mid from long monopolization by far
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(0.35));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(0.60));

        // Only activate guarded help when one branch is really worse
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(0.20));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(1.15));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(4096));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(0.50));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(0.75));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(0.03));

        // explicitly OFF
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableDominantFlowGuard",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantGuardFrac",
                        DoubleValue(relayDominantGuardFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayDominantPenaltyFrac",
                        DoubleValue(relayDominantPenaltyFrac));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableAsymmetryTrigger",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinDeficitFrac",
                        DoubleValue(relayAsymmetryMinDeficitFrac));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinRatio",
                        DoubleValue(relayAsymmetryMinRatio));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayAsymmetryMinGapBits",
                        UintegerValue(relayAsymmetryMinGapBits));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowWindowSec",
                        DoubleValue(relayRecentBorrowWindowSec));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayRecentBorrowShareCap",
                        DoubleValue(relayRecentBorrowShareCap));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakerOnly",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayPriorityTieBreakWeight",
                        DoubleValue(relayPriorityTieBreakWeight));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtGainFrac",
                        DoubleValue(0.05));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtCapBits",
                        UintegerValue(1048576));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange",
                        BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyWeightFrac",
                        DoubleValue(0.10));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyCapBits",
                        UintegerValue(1048576));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyTtlSec",
                        DoubleValue(5.0));
    }*/


}








struct ChainFlowConfig
{
    std::string flowLabel;
    uint32_t dstSite = 0;
    uint32_t dstNodeId = 0;
    uint32_t dstKmNodeId = 0;
    uint32_t configuredRateBps = 0;
    uint32_t priority = 0;
    uint16_t port = 0;
};

static std::string
BuildChainLoadTag(uint32_t chainHops,
                  uint32_t appRateToN6,
                  uint32_t appRateToN8,
                  uint32_t appRateToN10)
{
    std::ostringstream os;
    os << "CHAINH" << chainHops << "_" << BuildLoadTag(appRateToN6, appRateToN8, appRateToN10);
    return os.str();
}

static uint32_t
ClampChainDstHop(uint32_t hop, uint32_t chainHops)
{
    if (hop == 0)
    {
        return 0;
    }
    return std::min(hop, chainHops);
}

static uint32_t
AutoNearDstHop(uint32_t chainHops)
{
    if (chainHops <= 2)
    {
        return 0;
    }
    return std::max<uint32_t>(1, chainHops - 2);
}

static uint32_t
AutoMidDstHop(uint32_t chainHops)
{
    if (chainHops <= 1)
    {
        return 0;
    }
    return std::max<uint32_t>(1, chainHops - 1);
}

static std::vector<ChainFlowConfig>
BuildChainFlows(uint32_t chainHops,
                uint32_t appRateToN6,
                uint32_t appRateToN8,
                uint32_t appRateToN10,
                uint32_t relayPrioToN6,
                uint32_t relayPrioToN8,
                uint32_t relayPrioToN10,
                uint32_t dstHopToN6,
                uint32_t dstHopToN8,
                uint32_t dstHopToN10)
{
    if (dstHopToN6 == 0)
    {
        dstHopToN6 = AutoNearDstHop(chainHops);
    }
    if (dstHopToN8 == 0)
    {
        dstHopToN8 = AutoMidDstHop(chainHops);
    }
    if (dstHopToN10 == 0)
    {
        dstHopToN10 = chainHops;
    }

    dstHopToN6 = ClampChainDstHop(dstHopToN6, chainHops);
    dstHopToN8 = ClampChainDstHop(dstHopToN8, chainHops);
    dstHopToN10 = ClampChainDstHop(dstHopToN10, chainHops);

    std::vector<ChainFlowConfig> flows;
    std::set<uint32_t> usedDstSites;

    auto tryAddFlow = [&](const std::string& label,
                          uint32_t dstSite,
                          uint32_t rateBps,
                          uint32_t priority,
                          uint16_t port)
    {
        if (rateBps == 0 || dstSite == 0 || dstSite > chainHops)
        {
            return;
        }
        if (!usedDstSites.insert(dstSite).second)
        {
            return;
        }

        ChainFlowConfig cfg;
        cfg.flowLabel = label;
        cfg.dstSite = dstSite;
        cfg.configuredRateBps = rateBps;
        cfg.priority = priority;
        cfg.port = port;
        flows.push_back(cfg);
    };

    // Keep far flow first, then mid, then near. This preserves the longest
    // path on short chains where automatic destinations could otherwise collide.
    tryAddFlow("chain_far",  dstHopToN10, appRateToN10, relayPrioToN10, 8081);
    tryAddFlow("chain_mid",  dstHopToN8,  appRateToN8,  relayPrioToN8,  8082);
    tryAddFlow("chain_near", dstHopToN6,  appRateToN6,  relayPrioToN6,  8083);

    std::sort(flows.begin(), flows.end(),
              [](const ChainFlowConfig& a, const ChainFlowConfig& b)
              {
                  if (a.dstSite != b.dstSite)
                  {
                      return a.dstSite < b.dstSite;
                  }
                  return a.port < b.port;
              });

    return flows;
}

static void
ApplyChainFlowProfilesToAllKms(const NodeContainer& n,
                               const std::vector<ChainFlowConfig>& flows)
{
    for (uint32_t ni = 0; ni < n.GetN(); ++ni)
    {
        Ptr<Node> node = n.Get(ni);

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            for (const auto& flow : flows)
            {
                if (flow.dstKmNodeId == 0)
                {
                    continue;
                }
                kms->SetRelayFlowProfile(flow.dstKmNodeId,
                                         flow.configuredRateBps,
                                         flow.priority);
            }
        }
    }
}


static void
ConfigureSourceWinnerRecommendationOnAllKms(const NodeContainer& n,
                                            bool enableRecommendation,
                                            bool enableDebug,
                                            bool strictMode)
{
    for (uint32_t ni = 0; ni < n.GetN(); ++ni)
    {
        Ptr<Node> node = n.Get(ni);

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            kms->SetAttribute("EnableSourceWinnerRecommendation",
                              BooleanValue(enableRecommendation));
            kms->SetAttribute("EnableSourceWinnerDebugLog",
                              BooleanValue(enableDebug));
            kms->SetAttribute("SourceWinnerStrictMode",
                              BooleanValue(strictMode));

            // default: only recommendation consumer, not coordinator
            kms->SetAttribute("EnableSourceWinnerCoordinator",
                              BooleanValue(false));
        }
    }
}

static void
ConfigureSourceWinnerCoordinatorOnKmsNode(const NodeContainer& n,
                                          uint32_t coordinatorNodeId)
{
    for (uint32_t ni = 0; ni < n.GetN(); ++ni)
    {
        Ptr<Node> node = n.Get(ni);

        if (node->GetId() != coordinatorNodeId)
        {
            continue;
        }

        for (uint32_t ai = 0; ai < node->GetNApplications(); ++ai)
        {
            Ptr<QKDKeyManagerSystemApplication> kms =
                node->GetApplication(ai)->GetObject<QKDKeyManagerSystemApplication>();

            if (!kms)
            {
                continue;
            }

            kms->SetAttribute("EnableSourceWinnerCoordinator",
                              BooleanValue(true));

            std::cout << "[SRC-COORD] enabled on node " << coordinatorNodeId
                      << " appIdx=" << ai << std::endl;
        }
    }
}

int main (int argc, char *argv[])
{
    Packet::EnablePrinting();
    PacketMetadata::Enable();

    NS_LOG_INFO("Create chain-QKD nodes.");

    // ---------------- Simulation defaults ----------------
    double appHoldTime = 0.5;
    uint16_t simulationTime = 220;
    uint16_t appStartTime = 50;
    uint16_t appStopTime = 200;
    uint16_t qkdStartTime = 0;
    uint16_t qkdStopTime = 220;

    uint32_t authenticationType = 1; // 0=none, 1=VMAC, 2=MD5, 3=SHA1
    uint32_t encryptionType = 1;     // 0=none, 1=OTP, 2=AES
    uint32_t numberOfKeyToFetchFromKMS = 1; //////////////////////////////////////////////////////////////////////
    uint32_t aesLifetime = 1000; // bytes
    uint32_t keyBufferLengthEncryption = 3;
    uint32_t keyBufferLengthAuthentication = 6;
    uint32_t useCrypto = 0;

    uint32_t appPacketSize = 256; // bytes
    uint32_t ppKeyRate = 10000;   // bps
    uint32_t ppKeySize = 8192;    // bits
    uint32_t ppPacketSize = 100;  // bytes
    uint32_t ppRate = 1000;       // bps

    bool trace = false;
    uint32_t rngRun = 1;
    uint32_t seed = 100;

    // ---------------- Chain experiment defaults ----------------
    // chainHops = number of QKD hops between source and sink.
    // Example:
    //   chainHops=2 -> sites S0-S1-S2
    //   chainHops=4 -> sites S0-S1-S2-S3-S4
    //   chainHops=6 -> sites S0-S1-S2-S3-S4-S5-S6
    uint32_t chainHops = 2;

    // Three chain flows with shared prefix.
    // We reuse the legacy "ToN6/ToN8/ToN10" names so your existing
    // CSV merge/analyze scripts still work without modification.
    uint32_t appRateToN6 = 20000;   // near flow
    uint32_t appRateToN8 = 50000;   // mid flow
    uint32_t appRateToN10 = 100000; // far flow

    uint32_t relayPrioToN6 = 1;
    uint32_t relayPrioToN8 = 2;
    uint32_t relayPrioToN10 = 3;

    // Destination hops counted from source site S0.
    // 0 means auto:
    //   ToN6  -> max(1, chainHops-2) for chainHops >= 3, otherwise disabled
    //   ToN8  -> max(1, chainHops-1)
    //   ToN10 -> chainHops
    uint32_t dstHopToN6 = 0;
    uint32_t dstHopToN8 = 0;
    uint32_t dstHopToN10 = 0;

    // Buffer parameters
    uint32_t qMin = 1024;
    uint32_t qThr = 62500;
    uint32_t qCap = 150000;

    uint32_t sMin = 0;
    uint32_t sThr = 32000;
    uint32_t sCap = 42000;

    // QoS scenario defaults
    std::string scenario = "A9"; // A0, A7, A8 recommended for chain validation

    // Relay borrowing parameters
    uint32_t relayBorrowPolicy = 3; // 0=EQ,1=RATE,2=PRIO,3=HYB
    double relayBorrowBudgetFrac = 1.00;
    uint32_t relayBorrowBatchCapBits = 10240;
    double relayHybridRateWeight = 0.50;
    double relayHybridPriorityWeight = 0.50;

    bool enableDominantFlowGuard = true;
    double relayDominantGuardFrac = 0.70;
    double relayBorrowCooldownSec = 0.00;
    bool relayPriorityTieBreakerOnly = true;
    double relayPriorityTieBreakWeight = 0.05;

    bool enableAsymmetryTrigger = false;
    double relayAsymmetryMinDeficitFrac = 0.30;
    double relayAsymmetryMinRatio = 1.25;
    uint32_t relayAsymmetryMinGapBits = 0;

    double relayRecentBorrowWindowSec = 1.0;
    double relayRecentBorrowShareCap = 0.60;
    double relayDominantPenaltyFrac = 0.20;
    double relayFeederBorrowCooldownSec = 0.00;

    bool enableRelayFixedWinnerDebug = false;
    uint32_t relayFixedWinnerDst = 19;

    CommandLine cmd;
    cmd.AddValue("scenario", "Scenario: A0, A7, A8, A9 (chain validation recommended)", scenario);
    cmd.AddValue("chainHops", "Number of QKD hops in simple chain (e.g. 2, 4, 6)", chainHops);
    cmd.AddValue("appRateToN6", "Near-flow application rate in bps", appRateToN6);
    cmd.AddValue("appRateToN8", "Mid-flow application rate in bps", appRateToN8);
    cmd.AddValue("appRateToN10", "Far-flow application rate in bps", appRateToN10);

    cmd.AddValue("relayPrioToN6", "Priority for near flow", relayPrioToN6);
    cmd.AddValue("relayPrioToN8", "Priority for mid flow", relayPrioToN8);
    cmd.AddValue("relayPrioToN10", "Priority for far flow", relayPrioToN10);

    cmd.AddValue("dstHopToN6", "Destination hop for near flow; 0=auto", dstHopToN6);
    cmd.AddValue("dstHopToN8", "Destination hop for mid flow; 0=auto", dstHopToN8);
    cmd.AddValue("dstHopToN10", "Destination hop for far flow; 0=auto", dstHopToN10);

    cmd.AddValue("qCap", "Q-buffer threshold cap in bits", qCap);
    cmd.AddValue("qThr", "Fixed Q-buffer threshold in bits", qThr);

    cmd.AddValue("simTime", "Simulation time (seconds)", simulationTime);
    cmd.AddValue("appHoldTime", "How long QKDApp004 waits before close", appHoldTime);
    cmd.AddValue("appStartTime", "Application start time (seconds)", appStartTime);
    cmd.AddValue("appStopTime", "Application stop time (seconds)", appStopTime);
    cmd.AddValue("qkdStartTime", "QKD start time (seconds)", qkdStartTime);
    cmd.AddValue("qkdStopTime", "QKD stop time (seconds)", qkdStopTime);
    cmd.AddValue("encryptionType", "Type of encryption to be used", encryptionType);
    cmd.AddValue("authenticationType", "Type of authentication to be used", authenticationType);
    cmd.AddValue("aesLifetime", "How many packets to encrypt with the same AES key?", aesLifetime);
    cmd.AddValue("keyBufferLengthEncryption", "How many keys to store locally for encryption?", keyBufferLengthEncryption);
    cmd.AddValue("keyBufferLengthAuthentication", "How many keys to store locally for authentication?", keyBufferLengthAuthentication);
    cmd.AddValue("useCrypto", "Perform crypto functions?", useCrypto);
    cmd.AddValue("seed", "Random seed value", seed);
    cmd.AddValue("trace", "Enable datapath stats and pcap traces", trace);
    cmd.AddValue("rngRun", "Random run number (ns-3 RngSeedManager::SetRun)", rngRun);

    cmd.AddValue("relayBorrowPolicy", "Relay borrow policy: 0=EQ,1=RATE,2=PRIO,3=HYB", relayBorrowPolicy);
    cmd.AddValue("relayBorrowBudgetFrac", "Fraction of relay borrow window used in one guarded action", relayBorrowBudgetFrac);
    cmd.AddValue("relayBorrowBatchCapBits", "Absolute cap for one guarded relay-feed batch; 0 => one key", relayBorrowBatchCapBits);
    cmd.AddValue("relayHybridRateWeight", "HYB weight for normalized rate", relayHybridRateWeight);
    cmd.AddValue("relayHybridPriorityWeight", "HYB weight for normalized priority", relayHybridPriorityWeight);
    cmd.AddValue("enableDominantFlowGuard", "Enable dominant-flow guard for relay borrowing", enableDominantFlowGuard);
    cmd.AddValue("relayDominantGuardFrac", "Guard fraction for dominant downstream branch", relayDominantGuardFrac);
    cmd.AddValue("relayBorrowCooldownSec", "Cooldown between successful guarded borrow assists", relayBorrowCooldownSec);
    cmd.AddValue("relayPriorityTieBreakerOnly", "If true, priority acts only as a small tie-breaker in HYB", relayPriorityTieBreakerOnly);
    cmd.AddValue("relayPriorityTieBreakWeight", "Tie-break weight used for priority", relayPriorityTieBreakWeight);

    cmd.AddValue("enableAsymmetryTrigger", "Enable asymmetry-based activation trigger", enableAsymmetryTrigger);
    cmd.AddValue("relayAsymmetryMinDeficitFrac", "Minimum normalized deficit for asymmetry trigger", relayAsymmetryMinDeficitFrac);
    cmd.AddValue("relayAsymmetryMinRatio", "Minimum ratio between target and sibling deficit", relayAsymmetryMinRatio);
    cmd.AddValue("relayAsymmetryMinGapBits", "Minimum absolute deficit gap in bits", relayAsymmetryMinGapBits);
    cmd.AddValue("relayRecentBorrowWindowSec", "Recent borrow window for dominance tracking", relayRecentBorrowWindowSec);
    cmd.AddValue("relayRecentBorrowShareCap", "Maximum recent guarded-borrow share before penalization", relayRecentBorrowShareCap);
    cmd.AddValue("relayDominantPenaltyFrac", "Score multiplier after recent-borrow dominance", relayDominantPenaltyFrac);
    cmd.AddValue("relayFeederBorrowCooldownSec", "Cooldown between two successful assists on same feeder", relayFeederBorrowCooldownSec);

    cmd.AddValue("enableRelayFixedWinnerDebug",
             "If true, below-threshold guarded borrow is allowed only for one fixed relay destination.",
             enableRelayFixedWinnerDebug);

    cmd.AddValue("relayFixedWinnerDst",
                "Fixed relay destination allowed to borrow below threshold in debug mode.",
                relayFixedWinnerDst);

    cmd.Parse(argc, argv);
            std::cout << "[CHAIN-CMD] scenario=" << scenario
              << " chainHops=" << chainHops
              << " qThr=" << qThr
              << " relayBorrowBatchCapBits=" << relayBorrowBatchCapBits
              << " seed=" << seed
              << " rngRun=" << rngRun
              << std::endl;


    if (chainHops < 1)
    {
        NS_FATAL_ERROR("chainHops must be >= 1");
    }

    const uint32_t nSites = chainHops + 1;
    const uint32_t totalNodes = 3 * nSites; // per site: QKD, KM, CTRL

    NodeContainer n;
    n.Create(totalNodes);

    const std::string loadTag = BuildChainLoadTag(chainHops,
                                                   appRateToN6,
                                                   appRateToN8,
                                                   appRateToN10);
    const uint32_t totalOfferedRate = BuildTotalOfferedRate(appRateToN6,
                                                            appRateToN8,
                                                            appRateToN10);

    std::cout << "[CHAIN] scenario=" << scenario
              << " chainHops=" << chainHops
              << " nSites=" << nSites
              << " loadTag=" << loadTag
              << " rates=(" << appRateToN6 << "," << appRateToN8 << "," << appRateToN10 << ")"
              << " totalOfferedRate=" << totalOfferedRate
              << " bps"
              << std::endl;

    ApplyScenarioDefaults(scenario,
                      qMin, qThr, qCap,
                      sMin, sThr, sCap,
                      relayBorrowPolicy,
                      relayBorrowBudgetFrac,
                      relayBorrowBatchCapBits,
                      relayHybridRateWeight,
                      relayHybridPriorityWeight,
                      enableDominantFlowGuard,
                      relayDominantGuardFrac,
                      relayBorrowCooldownSec,
                      relayPriorityTieBreakerOnly,
                      relayPriorityTieBreakWeight,
                      enableAsymmetryTrigger,
                      relayAsymmetryMinDeficitFrac,
                      relayAsymmetryMinRatio,
                      relayAsymmetryMinGapBits,
                      relayRecentBorrowWindowSec,
                      relayRecentBorrowShareCap,
                      relayDominantPenaltyFrac,
                      relayFeederBorrowCooldownSec,
                      enableRelayFixedWinnerDebug,
                      relayFixedWinnerDst);

    ns3::RngSeedManager::SetSeed(seed);
    RngSeedManager::SetRun(rngRun);
    srand(seed + rngRun);

    InternetStackHelper internet;
    internet.Install(n);

    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    mobility.Install(n);

    NS_LOG_INFO("Create channels.");
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", StringValue("50Mbps"));
    p2p.SetChannelAttribute("Delay", StringValue("2ms"));

    auto QkdNode = [&](uint32_t siteIdx) { return n.Get(3 * siteIdx + 0); };
    auto KmNode  = [&](uint32_t siteIdx) { return n.Get(3 * siteIdx + 1); };
    auto CtlNode = [&](uint32_t siteIdx) { return n.Get(3 * siteIdx + 2); };

    std::vector<NetDeviceContainer> qkdLinkDevs;   // S_i.QKD <-> S_{i+1}.QKD
    std::vector<NetDeviceContainer> kmLinkDevs;    // S_i.KM  <-> S_{i+1}.KM
    std::vector<NetDeviceContainer> localLinkDevs; // S_i.QKD <-> S_i.KM

    for (uint32_t i = 0; i < nSites; ++i)
    {
        localLinkDevs.push_back(p2p.Install(NodeContainer(QkdNode(i), KmNode(i))));
    }

    for (uint32_t i = 0; i < chainHops; ++i)
    {
        qkdLinkDevs.push_back(p2p.Install(NodeContainer(QkdNode(i), QkdNode(i + 1))));
        kmLinkDevs.push_back(p2p.Install(NodeContainer(KmNode(i), KmNode(i + 1))));
    }

    NS_LOG_INFO("Assign IP addresses.");
    Ipv4AddressHelper ipv4;
    uint32_t subnetIdx = 1;

    std::vector<Ipv4InterfaceContainer> localIfaces(nSites);
    std::vector<Ipv4InterfaceContainer> qkdIfaces(chainHops);
    std::vector<Ipv4InterfaceContainer> kmIfaces(chainHops);

    auto setSubnetAndAssign = [&](NetDeviceContainer& ndc) -> Ipv4InterfaceContainer
    {
        std::ostringstream net;
        net << "10.1." << subnetIdx << ".0";
        ++subnetIdx;
        ipv4.SetBase(net.str().c_str(), "255.255.255.0");
        return ipv4.Assign(ndc);
    };

    for (uint32_t i = 0; i < nSites; ++i)
    {
        localIfaces[i] = setSubnetAndAssign(localLinkDevs[i]);
    }
    for (uint32_t i = 0; i < chainHops; ++i)
    {
        qkdIfaces[i] = setSubnetAndAssign(qkdLinkDevs[i]);
        kmIfaces[i]  = setSubnetAndAssign(kmLinkDevs[i]);
    }

    QKDAppHelper QAHelper;
    QKDLinkHelper QLinkHelper;

    uint32_t qbufMax = 250880; //250 000
    uint32_t rbufMax = 64000;

    Config::SetDefault("ns3::QBuffer::EnableStats", BooleanValue(true));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap", UintegerValue(qCap));
    Config::SetDefault("ns3::SBuffer::SMaxThresholdCap", UintegerValue(sCap));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold", BooleanValue(false));

    std::vector<Ptr<QKDControl>> controls;
    for (uint32_t i = 0; i < nSites; ++i)
    {
        controls.push_back(QLinkHelper.InstallQKDNController(CtlNode(i)));
    }

    QLinkHelper.ConfigureQBuffers(controls,
                                  1024,
                                  qThr,
                                  qbufMax,
                                  512);

    QLinkHelper.ConfigureRSBuffers(controls,
                                   0,
                                   16000,
                                   rbufMax,
                                   512);

    // Install key managers on all KM nodes
    for (uint32_t i = 0; i < nSites; ++i)
    {
        Ipv4Address kmAddr;
        if (i == 0)
        {
            kmAddr = kmIfaces[0].GetAddress(0);
        }
        else
        {
            kmAddr = kmIfaces[i - 1].GetAddress(1);
        }

        QAHelper.InstallKeyManager(
            KmNode(i),
            kmAddr,
            80,
            controls[i]);
    }

    // Install one post-processing application per adjacent QKD link
    ApplicationContainer postprocessingApplications;
    for (uint32_t i = 0; i < chainHops; ++i)
    {
        postprocessingApplications.Add(
            QAHelper.InstallPostProcessing(
                QkdNode(i),
                QkdNode(i + 1),
                InetSocketAddress(qkdIfaces[i].GetAddress(0), static_cast<uint16_t>(2000 + i)),
                InetSocketAddress(qkdIfaces[i].GetAddress(1), static_cast<uint16_t>(2000 + i)),
                CtlNode(i),
                CtlNode(i + 1),
                ppKeySize,
                DataRate(ppKeyRate),
                ppPacketSize,
                DataRate(ppRate)));
    }
    postprocessingApplications.Start(Seconds(qkdStartTime));
    postprocessingApplications.Stop(Seconds(qkdStopTime));

    Config::SetDefault("ns3::QKDApp014::NumberOfKeyToFetchFromKMS", UintegerValue(numberOfKeyToFetchFromKMS));
    Config::SetDefault("ns3::QKDApp014::AuthenticationType", UintegerValue(authenticationType));
    Config::SetDefault("ns3::QKDApp014::EncryptionType", UintegerValue(encryptionType));
    Config::SetDefault("ns3::QKDApp014::AESLifetime", UintegerValue(aesLifetime));
    Config::SetDefault("ns3::QKDApp014::UseCrypto", UintegerValue(useCrypto));

        // ---- Multi-application chain with shared prefix ----
    const uint32_t srcSite = 0;
    std::vector<ChainFlowConfig> chainFlows =
        BuildChainFlows(chainHops,
                        appRateToN6,
                        appRateToN8,
                        appRateToN10,
                        relayPrioToN6,
                        relayPrioToN8,
                        relayPrioToN10,
                        dstHopToN6,
                        dstHopToN8,
                        dstHopToN10);

    if (chainFlows.empty())
    {
        NS_FATAL_ERROR("No valid chain flows were created. Check appRate*/dstHop* parameters.");
    }

    ApplicationContainer cryptographicApplications;
    for (auto& flow : chainFlows)
    {
        flow.dstNodeId = QkdNode(flow.dstSite)->GetId();
        flow.dstKmNodeId = KmNode(flow.dstSite)->GetId();

        std::cout << "[FLOW] " << flow.flowLabel
                  << " n" << QkdNode(srcSite)->GetId()
                  << " -> n" << flow.dstNodeId
                  << " dstSite=" << flow.dstSite
                  << " dstKmNodeId=" << flow.dstKmNodeId
                  << " rate=" << flow.configuredRateBps
                  << " priority=" << flow.priority
                  << std::endl;

        ApplicationContainer apps =
            QAHelper.InstallQKDApplication(
                QkdNode(srcSite),
                QkdNode(flow.dstSite),
                InetSocketAddress(qkdIfaces.front().GetAddress(0), flow.port),
                InetSocketAddress(qkdIfaces[flow.dstSite - 1].GetAddress(1), flow.port),
                CtlNode(srcSite),
                CtlNode(flow.dstSite),
                "tcp",
                appPacketSize,
                DataRate(flow.configuredRateBps),
                "etsi014");

        cryptographicApplications.Add(apps);

        RegisterFlowMetaForApps(apps,
                                flow.flowLabel,
                                flow.dstNodeId,
                                flow.dstKmNodeId,
                                flow.configuredRateBps,
                                flow.priority);
    }

    cryptographicApplications.Start(Seconds(appStartTime));
    cryptographicApplications.Stop(Seconds(appStopTime));

    ApplyChainFlowProfilesToAllKms(n, chainFlows);

    if (scenario == "A19" || scenario == "A20")
    {
        ConfigureSourceWinnerRecommendationOnAllKms(n, true, true, true);
        ConfigureSourceWinnerCoordinatorOnKmsNode(n, KmNode(srcSite)->GetId());
    }


    Ipv4GlobalRoutingHelper::PopulateRoutingTables();
    QLinkHelper.CreateTopologyGraph(controls);
    QLinkHelper.PopulateRoutingTables();
    QLinkHelper.AddGraphs();

    // ---- Statistics/traces ----
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/Tx", MakeCallback(&SentPacket));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/Rx", MakeCallback(&ReceivedPacket));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/Mx", MakeCallback(&MissedSendPacketCall));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/TxSig", MakeCallback(&SentPacketSig));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/RxSig", MakeCallback(&ReceivedPacketSig));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/TxKMS", MakeCallback(&SentPacketToKMS));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/RxKMS", MakeCallback(&ReceivedPacketFromKMS));

    std::ostringstream prefix;
    prefix << "buf_traces"
           << "_sc-" << scenario
           << "_enc-" << encryptionType
           << "_auth-" << authenticationType
           << "_load-" << loadTag
           << "_sum-" << totalOfferedRate
           << "_qThr-" << qThr
           << "_seed-" << seed
           << "_run-" << rngRun;
    OpenBufferTraceFiles(prefix.str());

    std::ostringstream sprefix;
    sprefix << "sbuf_traces"
            << "_sc-" << scenario
            << "_enc-" << encryptionType
            << "_auth-" << authenticationType
            << "_load-" << loadTag
            << "_sum-" << totalOfferedRate
            << "_qThr-" << qThr
            << "_seed-" << seed
            << "_run-" << rngRun;
    OpenSBufferTraceFiles(sprefix.str());

    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/CurrentChange",
                    MakeCallback(&OnCurrentCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/ThresholdChange",
                    MakeCallback(&OnThresholdCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/Mmax_printChange",
                    MakeCallback(&OnCapCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/KaiChange",
                    MakeCallback(&OnKaiCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/EwmaDeltaChange",
                    MakeCallback(&OnEwmaCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/ServeDecision",
                    MakeCallback(&OnServeDecisionCtx));

    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/$ns3::SBuffer/CurrentChange",
                    MakeCallback(&OnSCurrentCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/$ns3::SBuffer/ThresholdChange",
                    MakeCallback(&OnSThresholdCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/$ns3::SBuffer/SMmax_printChange",
                    MakeCallback(&OnSCapCtx));

    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/KeyServed",
                    MakeCallback(&KeyServed));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/QKDKeyGenerated",
                    MakeCallback(&KeyGenerated));

    auto matches = Config::LookupMatches(
        "/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/ThresholdChange");
    std::cout << "Threshold matches: " << matches.GetN() << std::endl;

    if (trace)
    {
        AsciiTraceHelper ascii;
        p2p.EnableAsciiAll(ascii.CreateFileStream("qkd_chain.tr"));
        p2p.EnablePcapAll("qkd_chain");
        AnimationInterface anim("qkd_chain.xml");
    }

    Simulator::Stop(Seconds(simulationTime));
    Simulator::Run();

    std::filesystem::create_directories("results_agg");

    std::ostringstream aggName;
    aggName << "results_agg/buffers_aggregate_summary"
            << "_sc-" << scenario
            << "_enc-" << encryptionType
            << "_auth-" << authenticationType
            << "_load-" << loadTag
            << "_sum-" << totalOfferedRate
            << "_qThr-" << qThr
            << "_seed-" << seed
            << "_run-" << rngRun
            << ".csv";
    QBuffer::DumpAggregatesCsv(aggName.str());

    std::ostringstream runSummaryName;
    runSummaryName << "results_agg/run_summary"
                   << "_sc-" << scenario
                   << "_enc-" << encryptionType
                   << "_auth-" << authenticationType
                   << "_load-" << loadTag
                   << "_sum-" << totalOfferedRate
                   << "_qThr-" << qThr
                   << "_seed-" << seed
                   << "_run-" << rngRun
                   << ".csv";

    // Reuse legacy CSV columns for compatibility with existing Python tools.
    WriteCombinedRunSummaryCsv(runSummaryName.str(),
                               scenario,
                               encryptionType,
                               authenticationType,
                               loadTag,
                               appRateToN6,
                               appRateToN8,
                               appRateToN10,
                               totalOfferedRate,
                               seed,
                               rngRun,
                               simulationTime,
                               appStartTime,
                               appStopTime,
                               aggName.str());

    std::ostringstream perAppSummaryName;
    perAppSummaryName << "results_agg/per_app_summary"
                      << "_sc-" << scenario
                      << "_enc-" << encryptionType
                      << "_auth-" << authenticationType
                      << "_load-" << loadTag
                      << "_sum-" << totalOfferedRate
                      << "_qThr-" << qThr
                      << "_seed-" << seed
                      << "_run-" << rngRun
                      << ".csv";

    CollectRelayBorrowStatsFromAllKms(n);

    WritePerAppSummaryCsv(perAppSummaryName.str(),
                          scenario,
                          encryptionType,
                          authenticationType,
                          loadTag,
                          appRateToN6,
                          appRateToN8,
                          appRateToN10,
                          totalOfferedRate,
                          seed,
                          rngRun);

    QLinkHelper.PrintGraphs();

    std::cout << "simTime:\t" << simulationTime << "\n";
    std::cout << "appStartTime:\t" << appStartTime << "\n";
    std::cout << "appStopTime:\t" << appStopTime << "\n";
    std::cout << "qkdStartTime:\t" << qkdStartTime << "\n";
    std::cout << "qkdStopTime:\t" << qkdStopTime << "\n";
    std::cout << "encryptionType:\t" << encryptionType << "\n";
    std::cout << "authenticationType:\t" << authenticationType << "\n";
    std::cout << "seed:\t" << seed << "\n";
    std::cout << "rngRun:\t" << rngRun << "\n";
    std::cout << "scenario:\t" << scenario << "\n";
    std::cout << "chainHops:\t" << chainHops << "\n";
    std::cout << "appRateToN6:\t" << appRateToN6 << "\n";
    std::cout << "appRateToN8:\t" << appRateToN8 << "\n";
    std::cout << "appRateToN10:\t" << appRateToN10 << "\n";
    std::cout << "dstHopToN6:\t" << dstHopToN6 << "\n";
    std::cout << "dstHopToN8:\t" << dstHopToN8 << "\n";
    std::cout << "dstHopToN10:\t" << dstHopToN10 << "\n";

    std::filesystem::create_directories("results");
    std::ostringstream fn;
    fn << "results/app_stats"
       << "_sc-" << scenario
       << "_enc-" << encryptionType
       << "_auth-" << authenticationType
       << "_load-" << loadTag
       << "_sum-" << totalOfferedRate
       << "_qThr-" << qThr
       << "_seed-" << seed
       << "_run-" << rngRun
       << ".txt";

    std::ofstream out(fn.str(), std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        NS_FATAL_ERROR("Cannot open stats output file: " << fn.str());
    }

    auto* oldBuf = std::cout.rdbuf(out.rdbuf());
    Ratio();
    std::cout.rdbuf(oldBuf);
    out.close();

    CloseBufferTraceFiles();
    CloseSBufferTraceFiles();

    Ratio();
    Simulator::Destroy();
}

///////////////////////////stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A9 --chainHops=6 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | grep --line-buffered "\[A11-" | tee a11_only.log


//////////////////stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A11 --chainHops=6 --enableRelayFixedWinnerDebug=1 --relayFixedWinnerDst=19 --qThr=100000 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | grep --line-buffered "\[A11-" | tee a11_only.log
//./ns3 run "examples_chain_qos_multiapp --scenario=A11 --chainHops=6 --enableRelayFixedWinnerDebug=1 --relayFixedWinnerDst=19 --qThr=100000 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1"


/*
rm -f a0_full.log a0_only.log
rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A0 --chainHops=6 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a0_full.log

*/

/*
rm -f a11_full.log a11_only.log
rm -f results_agg/per_app_summary_sc-A11_*.csv
rm -f results_agg/run_summary_sc-A11_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A11_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A11 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1 --relayBorrowBatchCapBits=8192" 2>&1 | tee a11_full.log

grep --line-buffered "\[A11-" a11_full.log > a11_only.log

////////////////////////////////////////////////////

rm -f a0_full.log
rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv
stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A0 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1 --relayBorrowBatchCapBits=10240" 2>&1 | tee a0_full.log

rm -f a11_full.log a11_only.log
rm -f results_agg/per_app_summary_sc-A11_*.csv
rm -f results_agg/run_summary_sc-A11_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A11_*.csv
stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A11 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1 --relayBorrowBatchCapBits=10240" 2>&1 | tee a11_full.log
grep --line-buffered "\[A11-" a11_full.log > a11_only.log

grep -c "A11-RELAY-SKIP-EARLY" a11_only.log
grep -c "reason=relay_active" a11_only.log

*/


/*

rm -f a0_full.log
rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv
stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A0 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1 --relayBorrowBatchCapBits=10240" 2>&1 | tee a0_full.log


rm -f a12_full.log a12_only.log
rm -f results_agg/per_app_summary_sc-A12_*.csv
rm -f results_agg/run_summary_sc-A12_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A12_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A12 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1 --relayBorrowBatchCapBits=10240" 2>&1 | tee a12_full.log

grep --line-buffered "\[A11-\|\[A12-" a12_full.log > a12_only.log

*/



/*

rm -f a0_full.log
rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv
stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A0 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1 --relayBorrowBatchCapBits=10240" 2>&1 | tee a0_full.log

rm -f a13_full.log a13_only.log
rm -f results_agg/per_app_summary_sc-A13_*.csv
rm -f results_agg/run_summary_sc-A13_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A13_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A13 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a13_full.log

grep --line-buffered "\[A11-\|\[A12-\|\[A13-" a13_full.log > a13_only.log




*/


/*
rm -f a13_full.log a13_only.log
rm -f results_agg/per_app_summary_sc-A13_*.csv
rm -f results_agg/run_summary_sc-A13_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A13_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A14 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a13_full.log


grep -E "\[A13-OWNER-ASSIST-PULSE|\[A13-PULSE-COMMIT|\[A13-OWNER-ASSIST-SKIP|\[A11-OWNER-ASSIST-ARM|\[A11-OWNER-ASSIST-REQ" a13_full.log > a13_only.log



*/


/*

rm -f a0_full.log a0_only.log
rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv

rm -f a14_full.log a14_only.log
rm -f results_agg/per_app_summary_sc-A14_*.csv
rm -f results_agg/run_summary_sc-A14_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A14_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A0 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a0_full.log
grep -E "\[A11-|\[A12-|\[A13-|\[A14-" a0_full.log > a0_only.log

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A14 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a14_full.log
grep -E "\[A11-|\[A12-|\[A13-|\[A14-" a14_full.log > a14_only.log


*/

/*

rm -f a0_full.log a0_only.log
rm -f a16_full.log a16_only.log

rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv

rm -f results_agg/per_app_summary_sc-A16_*.csv
rm -f results_agg/run_summary_sc-A16_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A16_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A0 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a0_full.log
grep -E "\[A11-|\[A12-|\[A13-|\[A14-|\[A15-|\[A16-" a0_full.log > a0_only.log

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp --scenario=A16 --chainHops=6 --relayFixedWinnerDst=19 --qThr=100352 --appStartTime=15 --encryptionType=1 --appRateToN6=20000 --appRateToN8=50000 --appRateToN10=100000 --seed=101 --rngRun=1" 2>&1 | tee a16_full.log
grep -E "\[A11-|\[A12-|\[A13-|\[A14-|\[A15-|\[A16-" a16_full.log > a16_only.log

grep -n "A16-WINNER-FIRST-ARM" a16_only.log
grep -n "A16-WINNER-FIRST-DISPATCH" a16_only.log
grep -n "A11-RELAY-DISPATCH" a16_only.log | head -80

ls -lt results_agg/per_app_summary_sc-A0_*.csv | head
ls -lt results_agg/per_app_summary_sc-A16_*.csv | head
ls -lt results_agg/run_summary_sc-A0_*.csv | head
ls -lt results_agg/run_summary_sc-A16_*.csv | head

*/


/*


./ns3 run "examples_chain_qos_multiapp \
--scenario=A0 \
--seed=101 \
--rngRun=1 \
--chainHops=6 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--qThr=100352" | tee a0_only.log

rm -f a17_only.log
rm -f results/*.csv results/*.png results/*.txt 2>/dev/null

./ns3 run "examples_chain_qos_multiapp \
--scenario=A17 \
--seed=101 \
--rngRun=1 \
--chainHops=6 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--qThr=100352" | tee a17_only.log

grep -E "A11-|A13-|A15-|A16-|A17-|URG-|ERROR|FATAL" a0_only.log

grep -E "A11-|A13-|A15-|A16-|A17-|URG-|ERROR|FATAL" a17_only.log



*/





/*
rm -f a0_full.log a0_only.log relay_borrow_trace_A0.csv
rm -f results_agg/per_app_summary_sc-A0_*.csv
rm -f results_agg/run_summary_sc-A0_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A0_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=A0 \
--chainHops=6 \
--qThr=100352 \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--seed=101 \
--rngRun=1 \
--relayBorrowBatchCapBits=10240" 2>&1 | tee a0_full.log

test -f results/relay_borrow_trace.csv && cp results/relay_borrow_trace.csv relay_borrow_trace_A0.csv

grep --line-buffered -E "\[A18-|\[A17-|\[A16-|\[A13-|\[A11-" a0_full.log > a0_only.log

-------------------------------------------------------------------------------------------
100352

rm -f a18_full.log a18_only.log relay_borrow_trace_A18.csv
rm -f results_agg/per_app_summary_sc-A18_*.csv
rm -f results_agg/run_summary_sc-A18_*.csv
rm -f results_agg/buffers_aggregate_summary_sc-A18_*.csv

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=A18 \
--chainHops=6 \
--qThr=80384 \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--seed=101 \
--rngRun=1 \
--relayBorrowBatchCapBits=10240" 2>&1 | tee a18_full.log

test -f results/relay_borrow_trace.csv && cp results/relay_borrow_trace.csv relay_borrow_trace_A18.csv

grep --line-buffered -E "\[A18-|\[A17-|\[A16-|\[A13-|\[A11-" a18_full.log > a18_only.log


*/

//////////////           ./run_p1_batch2.sh
////////////////         ./summarize_p1_batch2.sh

//////////////////////  
///                               ./run_p1_batch2_A0_A20.sh

//                   ./summarize_p1_batch2_A0_A20.sh


/*
A0


stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=A0 \
--chainHops=6 \
--qThr=80384 \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--relayBorrowBatchCapBits=10240 \
--seed=101 \
--rngRun=1" 2>&1 | tee a0_full.log


A19 - voli winnera


stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=A19 \
--chainHops=6 \
--qThr=80384 \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--relayBorrowBatchCapBits=10240 \
--seed=101 \
--rngRun=1" 2>&1 | tee a19_full.log

grep --line-buffered -E "\[SRC-WINNER-CAND|\[SRC-WINNER-SELECT|\[SRC-WINNER-ARM|\[SRC-WINNER-SEND|\[SRC-WINNER-STORE|\[SRC-WINNER-FWD|\[SRC-WINNER-USE" a19_full.log > a19_source_winner.log


grep --line-buffered -E "\[A19-TICKET-ARM|\[A19-TICKET-NONE|\[A11-BORROW-CANDIDATE|\[A11-BORROW-ARM|\[A11-BORROW-FILL-COMMIT|\[A16-CREDIT-SET|\[A16-CREDIT-CLEAR" a19_full.log > a19_borrow_only.log

grep --line-buffered -E "\[A11-RELAY-DISPATCH|\[A11-RELAY-SKIP-EARLY|\[A17-RELAY-CANDIDATE" a19_full.log > a19_dispatch.log

grep --line-buffered -E "\[SRC-WINNER-|\[A19-|\[A18-|\[A17-|\[A16-|\[A13-|\[A11-" a19_full.log > a19_debug_all.log

*/


/*

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=A0 \
--chainHops=6 \
--qThr=80384 \
--appStartTime=15 \
--encryptionType=1 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--relayBorrowBatchCapBits=10240 \
--seed=101 \
--rngRun=1" 2>&1 | tee a0_v1_full.log

stdbuf -oL -eL ./ns3 run "examples_chain_qos_multiapp \
--scenario=A20 \
--chainHops=6 \
--qThr=80384 \
--appStartTime=15 \
--encryptionType=2 \
--appRateToN6=20000 \
--appRateToN8=50000 \
--appRateToN10=100000 \
--relayBorrowBatchCapBits=10240 \
--seed=101 \
--rngRun=1" 2>&1 | tee a20_full.log

grep -E "\[A20-PATH-TXN-SOURCE-BEGIN\]|\[A20-PATH-BORROW-REQ-SEND\]|\[A20-PATH-BORROW-REQ-ACCEPT\]|\[A20-PATH-BORROW-STAGE-ARM\]|\[A20-PATH-BORROW-REQ-DOWNSTREAM-SENT\]|\[A20-PATH-TXN-FINAL\]|\[A20-PATH-BORROW-ACK-SEND\]|\[A20-PATH-BORROW-ACK-RECV\]|\[A20-PATH-BORROW-DONE-SOURCE\]" a20_full.log > a20_path_flow.log

grep -E "\[A11-OWNER-ASSIST-REQ\]|\[A11-OWNER-ASSIST-RSP\]|\[A11-OWNER-ASSIST-SERVE\]|\[A13-PULSE-COMMIT\]|\[A17-FAR-HOP-RSP\]" a20_full.log > a20_owner_assist.log

grep -E "\[A18-PATH-TICKET-ARM\]|\[A18-PATH-TXN-START\]|\[A18-PATH-TXN-FINISH\]|\[A18-PATH-TICKET-UPSTREAM-CONSUME\]|\[A18-PATH-TICKET-UPSTREAM-NONE\]|\[A20-FINAL-CHECK\]|\[A20-TICKET-DEBUG\]" a20_full.log > a20_ticket_txn_debug.log

grep -E "NS_ASSERT|NS_FATAL|terminate|SIGABRT|ERROR|FAIL|DROP|Conflict|BadRequest" a20_full.log > a20_errors.log

grep -E "\[A20-PATH-TXN-SOURCE-BEGIN\]|\[A20-PATH-BORROW-DONE-SOURCE\]" a20_full.log > a20_source_begin_done.log


----------------------------


grep "A20-PATH-TXN-SOURCE-BEGIN" a20_full.log > a20_begin.log
grep "A20-PATH-BORROW-DONE-SOURCE" a20_full.log > a20_done.log
grep "A20-PATH-TXN-FINAL" a20_full.log > a20_final.log
grep "A20-PATH-BORROW-REQ-FAIL" a20_full.log > a20_req_fail.log
grep "A20-PATH-BORROW-STALE-STAGE-DROP" a20_full.log > a20_stale_drop.log
grep "A20-STALE-STAGE-SIDEEFFECT-SKIP" a20_full.log > a20_stale_sideeffect_skip.log
grep "A20-RELAY-ASSIST-SEND-BLOCK" a20_full.log > a20_assist_send_block.log
grep "A20-RELAY-ASSIST-SERVE-BLOCK" a20_full.log > a20_assist_serve_block.log
grep "A16-ASSIST-GLOBAL-THR" a20_full.log > a20_assist_global_thr.log
grep "A11-OWNER-ASSIST-REQ" a20_full.log > a20_owner_assist_req.log

wc -l a20_begin.log a20_done.log a20_final.log a20_req_fail.log a20_stale_drop.log a20_stale_sideeffect_skip.log a20_assist_send_block.log a20_assist_serve_block.log a20_assist_global_thr.log a20_owner_assist_req.log





./run_p1_batch2_A0_A20_topology_disadvantage.sh

./summarize_p1_batch2_A0_A20_topology_disadvantage.sh



LATEST_DIR="$(ls -dt batch_runs_* | head -1)"
./summarize_p1_batch2_A0_A20_topology_disadvantage_v2.sh "$LATEST_DIR"


///nove

rm -rf results results_agg
rm -f leo_A20_static_multi_otp_qthr100352_triggerband_restore.log
rm -f restore_*.log
rm -f QKD_*.png *.plt

stdbuf -oL -eL ./ns3 run "examples_secoqc_leo_qos_multiapp \
--scenario=A20 \
--trafficMode=multi \
--enableGsLeoSkr=0 \
--relayBorrowBatchCapBits=10240 \
--simTime=900 \
--qkdStopTime=900 \
--appStartTime=80 \
--appStopTime=880 \
--encryptionType=1 \
--qThr=100352 \
--appRateNear=20000 \
--appRateMid=50000 \
--appRateFar=100000 \
--seed=101 \
--rngRun=1" 2>&1 | tee leo_A20_static_multi_otp_qthr100352_triggerband_restore.log


*/

/*
5.1 sekce

chmod +x run_chain_A0_A20_validation_3seeds.sh
chmod +x summarize_A0_A20_validation_generic_v3.sh


time ./run_chain_A0_A20_validation_3seeds.sh 2>&1 | tee chain_validation_master.log

LATEST_DIR="$(ls -dt batch_chain_validation_* | head -1)"

./summarize_A0_A20_validation_generic_v3.sh "$LATEST_DIR" 2>&1 | tee chain_validation_summary.log

ls -lah "$LATEST_DIR/_summary"

zip -9 -r chain_validation_results_with_summary.zip \
  "$LATEST_DIR/_summary" \
  chain_validation_master.log \
  chain_validation_summary.log

*/

/*
++HARD FLOOR test

./run_chain_threshold_hardfloor_ablation_1run_v1.sh

LATEST_DIR=$(ls -dt batch_chain_hardfloor_ablation_* | head -1)

./summarize_chain_threshold_hardfloor_ablation_v1.sh "$LATEST_DIR"

*/

/*
10 behu multichain + hard floor dohromady, 210 vysledku...

N_RUNS=10 \
time ./run_chain_threshold_hardfloor_ablation_1run_v1.sh 2>&1 | tee chain_hardfloor_ablation_10run_master.log

LATEST_HF="$(ls -dt batch_chain_hardfloor_ablation_* | head -1)"

./summarize_chain_threshold_hardfloor_ablation_v1.sh "$LATEST_HF" 2>&1 | tee chain_hardfloor_ablation_10run_summary.log

*/

/*
FIGS
*-----TOTO jsem pouzil""
is hard floor:
FIG_CASES=C1,C3,C5 SEED=101 RNG_RUN=1 INCLUDE_HARDFLOOR=1 INCLUDE_A20_HARDFLOOR=1 \
SIM_TIME=500 APP_START_TIME=15 APP_STOP_TIME=440 \
QKD_START_TIME=0 QKD_STOP_TIME=500 \
./run_chain_figures_long_1run_v2.sh 2>&1 | tee fig_chain_qbuf_sbuf_C1_C3_C5_long500_seed101_run1_with_A0_A20_hardfloor_master.log

*/


/*
50 runs:

N_RUNS=50 \
INCLUDE_A20_HARDFLOOR=1 \
RUN_LABEL=50run_4variants \
time ./run_chain_threshold_hardfloor_ablation_v3_progress.sh \
2>&1 | tee chain_hardfloor_ablation_50run_4variants_master.log

-------------------------------

LATEST_HF="$(ls -dt batch_chain_hardfloor_ablation_50run_4variants_* | head -1)"

./summarize_chain_threshold_hardfloor_ablation_v1.sh "$LATEST_HF" \
2>&1 | tee chain_hardfloor_ablation_50run_4variants_summary.log


*/