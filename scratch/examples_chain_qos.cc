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
    << "belowThrShare;belowThrBorrowShare;borrowEventsCount;"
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
                      double relayFeederBorrowCooldownSec)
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
}







static std::string
BuildChainLoadTag(uint32_t chainHops, uint32_t appRateBps)
{
    std::ostringstream os;
    os << "CHAINH" << chainHops << "_R" << FormatRateForTag(appRateBps);
    return os.str();
}

static void
ApplySingleFlowProfileToAllKms(const NodeContainer& n,
                               uint32_t dstKmNodeId,
                               uint32_t appRateBps,
                               uint32_t priority)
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

            kms->SetRelayFlowProfile(dstKmNodeId, appRateBps, priority);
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
    uint32_t numberOfKeyToFetchFromKMS = 3;
    uint32_t aesLifetime = 1000; // bytes
    uint32_t keyBufferLengthEncryption = 3;
    uint32_t keyBufferLengthAuthentication = 6;
    uint32_t useCrypto = 0;

    uint32_t appPacketSize = 800; // bytes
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
    uint32_t appRateChain = 50000; // bps
    uint32_t relayPriorityChain = 1;

    // Buffer parameters
    uint32_t qMin = 1024;
    uint32_t qThr = 62500;
    uint32_t qCap = 150000;

    uint32_t sMin = 0;
    uint32_t sThr = 32000;
    uint32_t sCap = 42000;

    // QoS scenario defaults
    std::string scenario = "A8"; // A0, A7, A8 recommended for chain validation

    // Relay borrowing parameters
    uint32_t relayBorrowPolicy = 3; // 0=EQ,1=RATE,2=PRIO,3=HYB
    double relayBorrowBudgetFrac = 1.00;
    uint32_t relayBorrowBatchCapBits = 65536;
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

    CommandLine cmd;
    cmd.AddValue("scenario", "Scenario: A0, A7, A8 (chain validation recommended)", scenario);
    cmd.AddValue("chainHops", "Number of QKD hops in simple chain (e.g. 2, 4, 6)", chainHops);
    cmd.AddValue("appRateChain", "Application rate for the single chain flow in bps", appRateChain);
    cmd.AddValue("relayPriorityChain", "Priority of the single chain flow", relayPriorityChain);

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

    cmd.Parse(argc, argv);

    if (chainHops < 1)
    {
        NS_FATAL_ERROR("chainHops must be >= 1");
    }

    const uint32_t nSites = chainHops + 1;
    const uint32_t totalNodes = 3 * nSites; // per site: QKD, KM, CTRL

    NodeContainer n;
    n.Create(totalNodes);

    const std::string loadTag = BuildChainLoadTag(chainHops, appRateChain);
    const uint32_t totalOfferedRate = appRateChain;

    std::cout << "[CHAIN] scenario=" << scenario
              << " chainHops=" << chainHops
              << " nSites=" << nSites
              << " loadTag=" << loadTag
              << " appRateChain=" << appRateChain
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
                          relayFeederBorrowCooldownSec);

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

    uint32_t qbufMax = 250000;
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

    // ---- One application over the whole chain ----
    const uint16_t communicationPort = 8081;
    const uint32_t srcSite = 0;
    const uint32_t dstSite = nSites - 1;
    const uint32_t dstNodeId = QkdNode(dstSite)->GetId();
    const uint32_t dstKmNodeId = KmNode(dstSite)->GetId();

    std::cout << "[FLOW] n" << QkdNode(srcSite)->GetId()
              << " -> n" << dstNodeId
              << " via chain of " << chainHops << " QKD hops"
              << " dstKmNodeId=" << dstKmNodeId
              << std::endl;

    ApplicationContainer cryptographicApplications;
    ApplicationContainer appChain =
        QAHelper.InstallQKDApplication(
            QkdNode(srcSite),
            QkdNode(dstSite),
            InetSocketAddress(qkdIfaces.front().GetAddress(0), communicationPort),
            InetSocketAddress(qkdIfaces.back().GetAddress(1), communicationPort),
            CtlNode(srcSite),
            CtlNode(dstSite),
            "tcp",
            appPacketSize,
            DataRate(appRateChain),
            "etsi014");

    cryptographicApplications.Add(appChain);

    RegisterFlowMetaForApps(appChain,
                            "chain_src_to_sink",
                            dstNodeId,
                            dstKmNodeId,
                            appRateChain,
                            relayPriorityChain);

    cryptographicApplications.Start(Seconds(appStartTime));
    cryptographicApplications.Stop(Seconds(appStopTime));

    ApplySingleFlowProfileToAllKms(n, dstKmNodeId, appRateChain, relayPriorityChain);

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

    // Reuse legacy CSV columns for compatibility:
    // appRateToN6 = appRateChain, appRateToN8 = 0, appRateToN10 = 0
    WriteCombinedRunSummaryCsv(runSummaryName.str(),
                               scenario,
                               encryptionType,
                               authenticationType,
                               loadTag,
                               appRateChain,
                               0,
                               0,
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
                          appRateChain,
                          0,
                          0,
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
    std::cout << "appRateChain:\t" << appRateChain << "\n";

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
