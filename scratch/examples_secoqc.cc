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

                g_relayBorrowedBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowedBitsForDst(meta.dstKmNodeId);

                g_relayReserveUsedBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayServedWhileBelowThrBitsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayServedWhileBelowThrBitsForDst(meta.dstKmNodeId);

                g_relayBorrowEventsByDstKm[meta.dstKmNodeId] +=
                    kms->GetRelayBorrowEventsForDst(meta.dstKmNodeId);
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


    //////////////////////////// KMS - distribute...
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayFlowDebt", BooleanValue(true));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtGainFrac", DoubleValue(0.25));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtWeightFrac", DoubleValue(0.50));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFlowDebtCapBits", UintegerValue(131072));

Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayUrgencyExchange", BooleanValue(true));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyWeightFrac", DoubleValue(0.50));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyCapBits", UintegerValue(131072));
Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RemoteRelayUrgencyTtlSec", DoubleValue(2.0));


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






int main (int argc, char *argv[])
{
    Packet::EnablePrinting();
    PacketMetadata::Enable ();
    //
    // Explicitly create the nodes required by the topology (shown above).
    //
    NS_LOG_INFO ("Create nodes.");
    NodeContainer n;
 
    double  appHoldTime = 0.5;
    uint16_t simulationTime = 500;
    uint16_t appStartTime = 50;
    uint16_t appStopTime = 200;
    uint16_t qkdStartTime = 0;
    uint16_t qkdStopTime = 500;
    uint32_t authenticationType = 1; //0-unauthenticated, 1-VMAC, 2,3-MD5,SHA1
    uint32_t encryptionType = 2; //0-unencrypted, 1-OTP, 2-AES256
    uint32_t numberOfKeyToFetchFromKMS = 3;
    uint32_t aesLifetime = 1000; //In bytes! 64GB = 68719476736B
    uint32_t keyBufferLengthEncryption = 3;
    uint32_t keyBufferLengthAuthentication = 6;
    uint32_t useCrypto = 0;
    NS_LOG_DEBUG(appHoldTime);
    NS_LOG_DEBUG(simulationTime);
    NS_LOG_DEBUG(encryptionType);
    NS_LOG_DEBUG(numberOfKeyToFetchFromKMS);
    NS_LOG_DEBUG(aesLifetime);
    NS_LOG_DEBUG(keyBufferLengthEncryption);
    NS_LOG_DEBUG(authenticationType);
    NS_LOG_DEBUG(keyBufferLengthAuthentication);
    NS_LOG_DEBUG(useCrypto);

    uint32_t appRate = 100000; //In bps     10 000 / 50 000 - 100 000 / 200 000
    uint32_t appPacketSize =  800; //In bytes
    uint32_t ppKeyRate = 10000; //In bps
    uint32_t ppKeySize = 8192; //In bytes
    uint32_t ppPacketSize = 100; //In bytes
    uint32_t ppRate = 1000;
    NS_LOG_DEBUG(appRate);
    NS_LOG_DEBUG(appPacketSize);
    NS_LOG_DEBUG(ppKeyRate);
    NS_LOG_DEBUG(ppKeySize);
    NS_LOG_DEBUG(ppPacketSize);
    NS_LOG_DEBUG(ppRate);

    bool trace = false;
    n.Create (18);

    //uint32_t stream = 15;
    uint32_t rngRun = 1;
    uint32_t seed = 100;

    // Configure command line parameters
    CommandLine cmd;

    ///////////////////////////////////////////////////////////////NASTAVOVAT/////////////////////////////
    /////////////./ns3 run "examples_secoqc --scenario=A0 --qThr=50000 --seed=101 --rngRun=1"

    ///A0=static+block, 
    ///A1=KAI(no EWMA), 
    ///A2=KAI+EWMA, 
    ///A3=no-threshold (thr=min, no block)"

    // QBuffer parametry (použij svoje proměnné z mainu)
    uint32_t qMin = 1024;              // nebo co používáš jako qbufMinBits
    uint32_t qThr = 100000;         // typicky default threshold
    uint32_t qCap = 150000;         // MaxThresholdCap (oranžová)

    // SBuffer parametry (použij svoje proměnné)
    uint32_t sMin = 0;              // nebo SMinimal
    uint32_t sThr = 32000;          // typicky start threshold
    uint32_t sCap = 42000;          // SMaxThresholdCap (oranžová)

    // ---------------- Scenario defaults (MUST be before buffers are created) ----------------

    std::string scenario = "A2"; // A0, A1, A2, A3    /////////////Works - A2
    cmd.AddValue("scenario",
                "Scenario: A0=static+block, A1=KAI(no EWMA), A2=KAI+EWMA, A3=no-threshold (thr=min, no block)",
                scenario);

    //cmd.AddValue("qMin", "Q-buffer minimum in bits", qMin);
    cmd.AddValue("qCap", "Q-buffer threshold cap in bits", qCap);
    cmd.AddValue("qThr", "Fixed Q-buffer threshold in bits", qThr);

    
    cmd.AddValue ("simTime", "Simulation time (seconds)", simulationTime);
    cmd.AddValue ("appHoldTime", "How long (seconds) should QKDApp004 wait to close socket to KMS after receiving REST response?", appHoldTime);
    cmd.AddValue ("appStartTime", "Application start time (seconds)", appStartTime);
    cmd.AddValue ("appStopTime", "Application stop time (seconds)", appStopTime);
    cmd.AddValue ("qkdStartTime", "QKD start time (seconds)", qkdStartTime);
    cmd.AddValue ("qkdStopTime", "QKD stop time (seconds)", qkdStopTime);
    cmd.AddValue ("encryptionType", "Type of encryption to be used", encryptionType);
    cmd.AddValue ("authenticationType", "Type of authentication to be used", authenticationType);
    cmd.AddValue ("aesLifetime", "How many packets to encrypt with the same AES key?", aesLifetime);
    cmd.AddValue ("keyBufferLengthEncryption", "How many keys to store in local buffer of QKDApp004 for encryption?", keyBufferLengthEncryption);
    cmd.AddValue ("keyBufferLengthAuthentication", "How many keys to store in local buffer of QKDApp004 for authentication?", keyBufferLengthAuthentication);
    cmd.AddValue ("useCrypto", "Perform crypto functions?", useCrypto);
    cmd.AddValue ("seed", "Random seed value", seed);
    cmd.AddValue ("trace", "Enable datapath stats and pcap traces", trace);
        ///////////////
    uint32_t appRateToN6  = 50000;
    uint32_t appRateToN8  = 50000;
    uint32_t appRateToN10 = 50000;

    /////////////////////////////////////////
    uint32_t relayBorrowPolicy = 0;   // 0=EQ, 1=RATE, 2=PRIO, 3=HYB

    uint32_t relayPrioToN6  = 3;
    uint32_t relayPrioToN8  = 2;
    uint32_t relayPrioToN10 = 1;

    double relayBorrowBudgetFrac = 1.00;
    uint32_t relayBorrowBatchCapBits = 65536; // allow larger guarded relay-feed batch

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
    //////////////////////////////////////////////////


    cmd.AddValue("appRateToN6",  "Application rate for flow n0->n6 in bps", appRateToN6);
    cmd.AddValue("appRateToN8",  "Application rate for flow n0->n8 in bps", appRateToN8);
    cmd.AddValue("appRateToN10", "Application rate for flow n0->n10 in bps", appRateToN10);

    cmd.AddValue("relayBorrowPolicy",
             "A5.2 relay borrow policy: 0=EQ,1=RATE,2=PRIO,3=HYB",
             relayBorrowPolicy);

    cmd.AddValue("relayPrioToN6",  "Priority for relay flow to N6",  relayPrioToN6);
    cmd.AddValue("relayPrioToN8",  "Priority for relay flow to N8",  relayPrioToN8);
    cmd.AddValue("relayPrioToN10", "Priority for relay flow to N10", relayPrioToN10);

    cmd.AddValue("relayBorrowBudgetFrac",
                "Fraction of relay borrow window used in one guarded action",
                relayBorrowBudgetFrac);

    cmd.AddValue("relayBorrowBatchCapBits",
                "Absolute cap for one guarded relay-feed batch; 0 => one key",
                relayBorrowBatchCapBits);

    cmd.AddValue("relayHybridRateWeight",
                "HYB weight for normalized rate",
                relayHybridRateWeight);

    cmd.AddValue("relayHybridPriorityWeight",
                "HYB weight for normalized priority",
                relayHybridPriorityWeight);

    cmd.AddValue("enableDominantFlowGuard",
            "Enable dominant-flow guard for relay borrowing",
            enableDominantFlowGuard);

    cmd.AddValue("relayDominantGuardFrac",
                "Fraction of guarded borrow budget effectively reserved for dominant downstream branch",
                relayDominantGuardFrac);

    cmd.AddValue("relayBorrowCooldownSec",
                "Cooldown between successful guarded borrow assists for the same relay destination",
                relayBorrowCooldownSec);

    cmd.AddValue("relayPriorityTieBreakerOnly",
                "If true, priority acts only as a small tie-breaker in HYB",
                relayPriorityTieBreakerOnly);

    cmd.AddValue("relayPriorityTieBreakWeight",
                "Small tie-break weight used for priority when RelayPriorityTieBreakerOnly=true",
                relayPriorityTieBreakWeight);

    cmd.AddValue("enableAsymmetryTrigger",
             "Enable asymmetry-based activation trigger for guarded relay borrowing",
             enableAsymmetryTrigger);

    cmd.AddValue("relayAsymmetryMinDeficitFrac",
                "Minimum normalized deficit required for asymmetry-triggered borrowing",
                relayAsymmetryMinDeficitFrac);

    cmd.AddValue("relayAsymmetryMinRatio",
                "Minimum ratio between target deficit and sibling deficit",
                relayAsymmetryMinRatio);

    cmd.AddValue("relayAsymmetryMinGapBits",
                "Minimum absolute deficit gap in bits; 0 => auto",
                relayAsymmetryMinGapBits);

    cmd.AddValue("relayRecentBorrowWindowSec",
                "Recent borrow window for dominance tracking",
                relayRecentBorrowWindowSec);

    cmd.AddValue("relayRecentBorrowShareCap",
                "Maximum recent guarded-borrow share before dominant branch is penalized",
                relayRecentBorrowShareCap);

    cmd.AddValue("relayDominantPenaltyFrac",
                "Score multiplier applied to dominant branch after recent-borrow dominance",
                relayDominantPenaltyFrac);

    cmd.AddValue("relayFeederBorrowCooldownSec",
                "Cooldown between two successful borrow assists on the same feeder",
                relayFeederBorrowCooldownSec);
    ////add
    cmd.AddValue ("rngRun", "Random run number (ns-3 RngSeedManager::SetRun)", rngRun);
    cmd.Parse (argc, argv);

    const std::string loadTag =
    BuildLoadTag(appRateToN6, appRateToN8, appRateToN10);

    const uint32_t totalOfferedRate =
        BuildTotalOfferedRate(appRateToN6, appRateToN8, appRateToN10);

    std::cout << "[LOAD] " << loadTag
            << " totalOfferedRate=" << totalOfferedRate
            << " bps"
            << std::endl;

    ///////////////////////////////////////////////////////////////////////////////////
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
    std::cout << "[SCENARIO] " << scenario
            << " qMin=" << qMin << " qThr=" << qThr << " qCap=" << qCap
            << " sMin=" << sMin << " sThr=" << sThr << " sCap=" << sCap
            << std::endl;
    /////////////////////////////////////////////////////////////////////////////////////        

    

    /////////////////////////////////////////////

    ns3::RngSeedManager::SetSeed(seed);
    //RngSeedManager::SetRun (stream);
    //srand( stream ); //seeding for the first time only!

    RngSeedManager::SetRun(rngRun);
    srand(seed + rngRun);

    ///Check
    std::cout << "[RNG] seed=" << seed << " rngRun=" << rngRun << std::endl;



    NodeContainer n0n2 = NodeContainer (n.Get(0), n.Get (2));
    NodeContainer n0n1 = NodeContainer (n.Get(0), n.Get (1));
    NodeContainer n1n3 = NodeContainer (n.Get(1), n.Get (3));
    NodeContainer n2n3 = NodeContainer (n.Get(2), n.Get (3));

    NodeContainer n2n4 = NodeContainer (n.Get(2), n.Get (4));
    NodeContainer n2n6 = NodeContainer (n.Get(2), n.Get (6));
    NodeContainer n3n5 = NodeContainer (n.Get(3), n.Get (5));
    NodeContainer n3n7 = NodeContainer (n.Get(3), n.Get (7));

    NodeContainer n4n5 = NodeContainer (n.Get(4), n.Get (5));
    NodeContainer n4n8 = NodeContainer (n.Get(4), n.Get (8));
    NodeContainer n5n9 = NodeContainer (n.Get(5), n.Get (9));
    NodeContainer n6n7 = NodeContainer (n.Get(6), n.Get (7));
    NodeContainer n6n8 = NodeContainer (n.Get(6), n.Get (8));
    NodeContainer n7n9 = NodeContainer (n.Get(7), n.Get (9));

    NodeContainer n8n10 = NodeContainer (n.Get(8), n.Get (10));
    NodeContainer n8n9 = NodeContainer (n.Get(8), n.Get (9));
    NodeContainer n9n11 = NodeContainer (n.Get(9), n.Get (11));
    NodeContainer n10n11 = NodeContainer (n.Get(10), n.Get (11));  

    InternetStackHelper internet; 
    internet.Install (n);

    // Set Mobility for all nodes
    MobilityHelper mobility;
    mobility.SetMobilityModel("ns3::ConstantPositionMobilityModel");
    mobility.Install(n);

    // We create the channels first without any IP addressing information
    NS_LOG_INFO ("Create channels.");
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute ("DataRate", StringValue ("50Mbps"));
    p2p.SetChannelAttribute ("Delay", StringValue ("2ms"));

    NetDeviceContainer d0d2 = p2p.Install (n0n2);
    NetDeviceContainer d0d1 = p2p.Install (n0n1);
    NetDeviceContainer d1d3 = p2p.Install (n1n3);
    NetDeviceContainer d2d3 = p2p.Install (n2n3);

    NetDeviceContainer d2d4 = p2p.Install (n2n4);
    NetDeviceContainer d2d6 = p2p.Install (n2n6);
    NetDeviceContainer d3d5 = p2p.Install (n3n5);
    NetDeviceContainer d3d7 = p2p.Install (n3n7);

    NetDeviceContainer d4d5 = p2p.Install (n4n5);
    NetDeviceContainer d4d8 = p2p.Install (n4n8);
    NetDeviceContainer d5d9 = p2p.Install (n5n9);
    NetDeviceContainer d6d7 = p2p.Install (n6n7);
    NetDeviceContainer d6d8 = p2p.Install (n6n8);
    NetDeviceContainer d7d9 = p2p.Install (n7n9);

    NetDeviceContainer d8d10 = p2p.Install (n8n10);
    NetDeviceContainer d8d9 = p2p.Install (n8n9);
    NetDeviceContainer d9d11 = p2p.Install (n9n11);
    NetDeviceContainer d10d11 = p2p.Install (n10n11);

    //
    // We've got the "hardware" in place.  Now we need to add IP addresses.
    //
    NS_LOG_INFO ("Assign IP Addresses.");
    Ipv4AddressHelper ipv4;

    ipv4.SetBase ("10.1.1.0", "255.255.255.0");
    Ipv4InterfaceContainer i0i2 = ipv4.Assign (d0d2);
    ipv4.SetBase ("10.1.2.0", "255.255.255.0");
    Ipv4InterfaceContainer i0i1 = ipv4.Assign (d0d1);
    ipv4.SetBase ("10.1.3.0", "255.255.255.0");
    Ipv4InterfaceContainer i1i3 = ipv4.Assign (d1d3);
    ipv4.SetBase ("10.1.4.0", "255.255.255.0");
    Ipv4InterfaceContainer i2i3 = ipv4.Assign (d2d3);

    ipv4.SetBase ("10.1.5.0", "255.255.255.0");
    Ipv4InterfaceContainer i2i4 = ipv4.Assign (d2d4);
    ipv4.SetBase ("10.1.6.0", "255.255.255.0");
    Ipv4InterfaceContainer i2i6 = ipv4.Assign (d2d6);
    ipv4.SetBase ("10.1.7.0", "255.255.255.0");
    Ipv4InterfaceContainer i3i5 = ipv4.Assign (d3d5);
    ipv4.SetBase ("10.1.8.0", "255.255.255.0");
    Ipv4InterfaceContainer i3i7 = ipv4.Assign (d3d7);

    ipv4.SetBase ("10.1.9.0", "255.255.255.0");
    Ipv4InterfaceContainer i4i5 = ipv4.Assign (d4d5);
    ipv4.SetBase ("10.1.10.0", "255.255.255.0");
    Ipv4InterfaceContainer i4i8 = ipv4.Assign (d4d8);
    ipv4.SetBase ("10.1.11.0", "255.255.255.0");
    Ipv4InterfaceContainer i5i9 = ipv4.Assign (d5d9);
    ipv4.SetBase ("10.1.12.0", "255.255.255.0");
    Ipv4InterfaceContainer i6i7 = ipv4.Assign (d6d7);
    ipv4.SetBase ("10.1.13.0", "255.255.255.0");
    Ipv4InterfaceContainer i6i8 = ipv4.Assign (d6d8);
    ipv4.SetBase ("10.1.14.0", "255.255.255.0");
    Ipv4InterfaceContainer i7i9 = ipv4.Assign (d7d9);

    ipv4.SetBase ("10.1.15.0", "255.255.255.0");
    Ipv4InterfaceContainer i8i10 = ipv4.Assign (d8d10);
    ipv4.SetBase ("10.1.16.0", "255.255.255.0");
    Ipv4InterfaceContainer i8i9 = ipv4.Assign (d8d9);
    ipv4.SetBase ("10.1.17.0", "255.255.255.0");
    Ipv4InterfaceContainer i9i11 = ipv4.Assign (d9d11);
    ipv4.SetBase ("10.1.18.0", "255.255.255.0");
    Ipv4InterfaceContainer i10i11 = ipv4.Assign (d10d11);

    QKDAppHelper QAHelper;
    QKDLinkHelper QLinkHelper;

    uint32_t qbufMax = 250000;
    uint32_t rbufMax = 64000;


    ////////////
    Config::SetDefault("ns3::QBuffer::EnableStats", BooleanValue(true));
    //////////////

    // --- společné: capy + SBuffer nikdy neblokuje spotřebu
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap", UintegerValue(qCap));
    Config::SetDefault("ns3::SBuffer::SMaxThresholdCap", UintegerValue(sCap));
    // --- scénáře
    // vždy: SBuffer nikdy nesmí blokovat spotřebu (soft threshold)
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold", BooleanValue(false));

    ////////////////////////////////////

    //  install QKD Control the node 5 and 6
    Ptr<QKDControl> controlSiteA = QLinkHelper.InstallQKDNController ( n.Get(12) );
    Ptr<QKDControl> controlSiteB = QLinkHelper.InstallQKDNController ( n.Get(13) );
    Ptr<QKDControl> controlSiteC = QLinkHelper.InstallQKDNController ( n.Get(14) );
    Ptr<QKDControl> controlSiteD = QLinkHelper.InstallQKDNController ( n.Get(15) );
    Ptr<QKDControl> controlSiteE = QLinkHelper.InstallQKDNController ( n.Get(16) );
    Ptr<QKDControl> controlSiteF = QLinkHelper.InstallQKDNController ( n.Get(17) );
    QLinkHelper.ConfigureQBuffers ( //Configure Q-Buffers
        {controlSiteA, controlSiteB, controlSiteC, controlSiteD, controlSiteE, controlSiteF},
        1024,       //min_bits
        qThr,       //thr_bits 100 000
        qbufMax,  //max_bits
        512         //default key size in bits
    );
    QLinkHelper.ConfigureRSBuffers ( //Configure S-Buffers for relay (RBuffers)!
        {controlSiteA, controlSiteB, controlSiteC, controlSiteD, controlSiteE, controlSiteF},
        0,     //min_bits
        16000, //thr_bits
        rbufMax, //max_bits
        512    //default key size in bits
    );

    //  install KMs on nodes 3 and 4
    QAHelper.InstallKeyManager(//Install key manager for site A
        n.Get(1),           //Node KM-A
        i1i3.GetAddress(0), //IP address KM-A
        80,                 //Port
        controlSiteA        //Assigned controller A
    );
    QAHelper.InstallKeyManager( //Install key manager for site B
        n.Get(3),           //Node KM-B
        i1i3.GetAddress(1), //IP address KM-B
        80,                 //Port
        controlSiteB        //Assigned controller B
    );
    QAHelper.InstallKeyManager(
        n.Get(5),
        i3i5.GetAddress(1),
        80,
        controlSiteC
    );
    QAHelper.InstallKeyManager(
        n.Get(7),
        i3i7.GetAddress(1),
        80,
        controlSiteD
    );
    QAHelper.InstallKeyManager(
        n.Get(9),
        i9i11.GetAddress(0),
        80,
        controlSiteE
    );
    QAHelper.InstallKeyManager(
        n.Get(11),
        i9i11.GetAddress(1),
        80,
        controlSiteF
    );

    NS_LOG_INFO ("Create Applications.");

    std::cout << "QKDsiteA: " << n.Get(0)->GetId() << " IP address: " << i0i2.GetAddress(0) << std::endl;
    std::cout << "QKDsiteB: " << n.Get(2)->GetId() << " IP address: " << i0i2.GetAddress(1) << std::endl;
    std::cout << "QKDsiteC: " << n.Get(4)->GetId() << " IP address: " << i2i4.GetAddress(1) << std::endl;
    std::cout << "KMsiteA: "  << n.Get(1)->GetId() << " IP address: " << i1i3.GetAddress(0) << std::endl;
    std::cout << "KMsiteB: "  << n.Get(3)->GetId() << " IP address: " << i1i3.GetAddress(1) << std::endl;
    std::cout << "KMsiteC: "  << n.Get(5)->GetId() << " IP address: " << i3i5.GetAddress(1) << std::endl;

    ApplicationContainer postprocessingApplications;
    postprocessingApplications.Add(
        QAHelper.InstallPostProcessing(
            n.Get(0),   //QKD module A
            n.Get(2),   //QKD module B
            InetSocketAddress (i0i2.GetAddress(0), 102),    //Address A
            InetSocketAddress (i0i2.GetAddress(1), 102),    //Address B
            n.Get(12),  //Controller-A
            n.Get(13),  //Controller-B
            ppKeySize,   //size of key to be added to QKD buffer
            DataRate (ppKeyRate), //average QKD key rate
            ppPacketSize,    //average data packet size
            DataRate (ppRate) //average data traffic rate
        )
    );
    postprocessingApplications.Add(
        QAHelper.InstallPostProcessing(
            n.Get(2),
            n.Get(4),
            InetSocketAddress (i2i4.GetAddress(0), 104),
            InetSocketAddress (i2i4.GetAddress(1), 104),
            n.Get(13),
            n.Get(14),
            ppKeySize,
            DataRate (ppKeyRate),
            ppPacketSize,
            DataRate (ppRate)
        )
    );
    postprocessingApplications.Add(
        QAHelper.InstallPostProcessing(
            n.Get(2),
            n.Get(6),
            InetSocketAddress (i2i6.GetAddress(0), 106),
            InetSocketAddress (i2i6.GetAddress(1), 106),
            n.Get(13),
            n.Get(15),
            ppKeySize,
            DataRate (ppKeyRate),
            ppPacketSize,
            DataRate (ppRate)
        )
    );
    postprocessingApplications.Add(
        QAHelper.InstallPostProcessing(
            n.Get(4),
            n.Get(8),
            InetSocketAddress (i4i8.GetAddress(0), 108),
            InetSocketAddress (i4i8.GetAddress(1), 108),
            n.Get(14),
            n.Get(16),
            ppKeySize,
            DataRate (7000), //@testing relay errors, use different ppKeyRate: e.g., 7000
            ppPacketSize,
            DataRate (ppRate)
        )
    );
    postprocessingApplications.Add(
        QAHelper.InstallPostProcessing(
            n.Get(6),
            n.Get(8),
            InetSocketAddress (i6i8.GetAddress(0), 110),
            InetSocketAddress (i6i8.GetAddress(1), 110),
            n.Get(15),
            n.Get(16),
            ppKeySize,
            DataRate (ppKeyRate),
            ppPacketSize,
            DataRate (ppRate)
        )
    );
    postprocessingApplications.Add(
        QAHelper.InstallPostProcessing(
            n.Get(8),
            n.Get(10),
            InetSocketAddress (i8i10.GetAddress(0), 112),
            InetSocketAddress (i8i10.GetAddress(1), 112),
            n.Get(16),
            n.Get(17),
            ppKeySize,
            DataRate (ppKeyRate),
            ppPacketSize,
            DataRate (ppRate)
        )
    );
    postprocessingApplications.Start (Seconds (qkdStartTime));
    postprocessingApplications.Stop (Seconds (qkdStopTime));


    //Set default values for applications created below
    Config::SetDefault ("ns3::QKDApp014::NumberOfKeyToFetchFromKMS", UintegerValue (numberOfKeyToFetchFromKMS));//Number of keys to obtain per request!
    Config::SetDefault ("ns3::QKDApp014::AuthenticationType", UintegerValue (authenticationType)); //(0-unauthenticated, 1-VMAC, 2-MD5, 3-SHA1)
    Config::SetDefault ("ns3::QKDApp014::EncryptionType", UintegerValue (encryptionType)); //(0-unencrypted, 1-OTP, 2-AES)
    Config::SetDefault ("ns3::QKDApp014::AESLifetime", UintegerValue (aesLifetime));
    Config::SetDefault ("ns3::QKDApp014::UseCrypto", UintegerValue (useCrypto));
  
     /*
    controlSiteA = n12 → endpoint/site kolem n0

    controlSiteB = n13 → endpoint/site kolem n2

    controlSiteC = n14 → endpoint/site kolem n4

    controlSiteD = n15 → endpoint/site kolem n6

    controlSiteE = n16 → endpoint/site kolem n8

    controlSiteF = n17 → endpoint/site kolem n10
    */

    ////////////
    ///*
    /*uint16_t communicationPort2 = 8082;
    ApplicationContainer cryptographicApplications2;
    cryptographicApplications2.Add(
        QAHelper.InstallQKDApplication(
            n.Get(0),   //Source Node
            n.Get(10),   //Destination Node
            InetSocketAddress (i0i2.GetAddress(0), communicationPort2), //Source address
            InetSocketAddress (i8i10.GetAddress(1), communicationPort2), //Destination address
            n.Get(12),   //Controller 1
            n.Get(17),   //Controller 2
            "tcp",      //Connection type
            appPacketSize, //Payload size
            DataRate (appRate), //Data rate
            "etsi014"   //Application type
        )
    );

    cryptographicApplications2.Start (Seconds (300));
    cryptographicApplications2.Stop (Seconds (400));*/
    //////////////
    /*
    uint16_t communicationPort = 8081;
    ApplicationContainer cryptographicApplications;
    cryptographicApplications.Add(
        QAHelper.InstallQKDApplication(
            n.Get(0),   //Source Node
            n.Get(10),   //Destination Node
            InetSocketAddress (i0i2.GetAddress(0), communicationPort), //Source address
            InetSocketAddress (i8i10.GetAddress(1), communicationPort), //Destination address
            n.Get(12),   //Controller 1
            n.Get(17),   //Controller 2
            "tcp",      //Connection type
            appPacketSize, //Payload size
            DataRate (appRate), //Data rate
            "etsi014"   //Application type
        )
    );
    cryptographicApplications.Start (Seconds (appStartTime));
    cryptographicApplications.Stop (Seconds (appStopTime));
    //*/



     /*
            ./ns3 run "examples_secoqc --scenario=A0 --qThr=25000 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A0 --qThr=100000 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
   
   ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=25000 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A2 --qThr=100000 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"

   ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=25000 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A5 --qThr=100000 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"
   */


   //     ./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --seed=101 --rngRun=1"


    // A5-EQ
    //./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --relayBorrowPolicy=0 --seed=101 --rngRun=1"

    // A5-RATE
    //./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --relayBorrowPolicy=1 --seed=101 --rngRun=1"

    // A5-PRIO
    //./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --relayBorrowPolicy=2 --relayPrioToN6=3 --relayPrioToN8=2 --relayPrioToN10=1 --seed=101 --rngRun=1"

    // A5-HYB
    //./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --appRateToN6=50000 --appRateToN8=50000 --appRateToN10=50000 --relayBorrowPolicy=3 --relayPrioToN6=3 --relayPrioToN8=2 --relayPrioToN10=1 --relayHybridRateWeight=0.5 --relayHybridPriorityWeight=0.5 --seed=101 --rngRun=1"
    
    // -----------------------------------------------------------------------------
    // A5 test: three simultaneous remote applications from the same source node n0
    // to three different remote destinations: n6, n8, n10.
    //
    // Goal:
    // - force multiple downstream relay candidates to coexist,
    // - so A5 multi-downstream selection has a real conflict to solve.
    // -----------------------------------------------------------------------------

    uint16_t communicationPort1 = 8081; // n0 -> n6
    uint16_t communicationPort2 = 8082; // n0 -> n8
    uint16_t communicationPort3 = 8083; // n0 -> n10

    // Start with the same offered load for all three applications.
    // Later we can try asymmetric rates (e.g. 200/100/50 kbps).
    /*
    uint32_t appRateToN6  = 50000;
    uint32_t appRateToN8  = 50000;
    uint32_t appRateToN10 = 50000;
    */
    
    //
    /*    
    uint32_t appRateToN6  = 50000;
    uint32_t appRateToN8  = 100000;
    uint32_t appRateToN10 = 200000;
    */

    /*
    uint32_t appRateToN6  = 50000;
    uint32_t appRateToN8  = 100000;
    uint32_t appRateToN10 = 150000;
    */

    ///////6.1.26////////////////////////////////
    // --- otevři output CSV pro buffery ---
    std::ostringstream prefix;
    prefix << "buf_traces"
        << "_sc-" << scenario
        << "_enc-" << encryptionType
        << "_auth-" << authenticationType
        << "_load-" << loadTag
        << "_sum-"  << totalOfferedRate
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
            << "_sum-"  << totalOfferedRate
            << "_qThr-" << qThr
            << "_seed-" << seed
            << "_run-" << rngRun;

    OpenSBufferTraceFiles(sprefix.str());
    /////////////////////

    
    ApplicationContainer cryptographicApplications;

    // -----------------------------------------------------------------------------
    // App 1: n0 -> n6
    // Controllers: site A (n12) -> site D (n15)
    // Destination IP: n6 interface on link n2-n6
    // -----------------------------------------------------------------------------
    /*cryptographicApplications.Add(
        QAHelper.InstallQKDApplication(
            n.Get(0),   // Source Node
            n.Get(6),   // Destination Node
            InetSocketAddress(i0i2.GetAddress(0), communicationPort1), // Source address on n0
            InetSocketAddress(i2i6.GetAddress(1), communicationPort1), // Destination address on n6
            n.Get(12),  // Controller for source site n0
            n.Get(15),  // Controller for destination site n6
            "tcp",      // Connection type
            appPacketSize,
            DataRate(appRateToN6),
            "etsi014"
        )
    );*/
    ApplicationContainer appN6 =
        QAHelper.InstallQKDApplication(
        n.Get(0),   // Source Node
        n.Get(6),   // Destination Node
        InetSocketAddress(i0i2.GetAddress(0), communicationPort1),
        InetSocketAddress(i2i6.GetAddress(1), communicationPort1),
        n.Get(12),
        n.Get(15),
        "tcp",
        appPacketSize,
        DataRate(appRateToN6),
        "etsi014"
    );
    cryptographicApplications.Add(appN6);

    RegisterFlowMetaForApps(appN6,
                                "n0_to_n6",
                                6u,
                                7u,
                                appRateToN6,
                                relayPrioToN6);

    // -----------------------------------------------------------------------------
    // App 2: n0 -> n8
    // Controllers: site A (n12) -> site E (n16)
    //
    // We intentionally choose one concrete n8 interface address.
    // Using i4i8.GetAddress(1) makes this flow naturally target the n4->n8 side.
    // If needed, you can later test i6i8.GetAddress(1) as an alternative.
    // -----------------------------------------------------------------------------
    /*cryptographicApplications.Add(
        QAHelper.InstallQKDApplication(
            n.Get(0),   // Source Node
            n.Get(8),   // Destination Node
            InetSocketAddress(i0i2.GetAddress(0), communicationPort2), // Source address on n0
            InetSocketAddress(i4i8.GetAddress(1), communicationPort2), // Destination address on n8
            n.Get(12),  // Controller for source site n0
            n.Get(16),  // Controller for destination site n8
            "tcp",
            appPacketSize,
            DataRate(appRateToN8),
            "etsi014"
        )
    );*/

    ApplicationContainer appN8 =
        QAHelper.InstallQKDApplication(
        n.Get(0),   // Source Node
        n.Get(8),   // Destination Node
        InetSocketAddress(i0i2.GetAddress(0), communicationPort2),
        InetSocketAddress(i4i8.GetAddress(1), communicationPort2),
        n.Get(12),
        n.Get(16),
        "tcp",
        appPacketSize,
        DataRate(appRateToN8),
        "etsi014"
    );
    cryptographicApplications.Add(appN8);

    RegisterFlowMetaForApps(appN8,
                                "n0_to_n8",
                                8u,
                                9u,
                                appRateToN8,
                                relayPrioToN8);

    // -----------------------------------------------------------------------------
    // App 3: n0 -> n10
    // Controllers: site A (n12) -> site F (n17)
    // Destination IP: n10 interface on link n8-n10
    // -----------------------------------------------------------------------------
    /*cryptographicApplications.Add(
        QAHelper.InstallQKDApplication(
            n.Get(0),   // Source Node
            n.Get(10),  // Destination Node
            InetSocketAddress(i0i2.GetAddress(0), communicationPort3), // Source address on n0
            InetSocketAddress(i8i10.GetAddress(1), communicationPort3), // Destination address on n10
            n.Get(12),  // Controller for source site n0
            n.Get(17),  // Controller for destination site n10
            "tcp",
            appPacketSize,
            DataRate(appRateToN10),
            "etsi014"
        )
    );*/
    ApplicationContainer appN10 =
        QAHelper.InstallQKDApplication(
        n.Get(0),   // Source Node
        n.Get(10),  // Destination Node
        InetSocketAddress(i0i2.GetAddress(0), communicationPort3),
        InetSocketAddress(i8i10.GetAddress(1), communicationPort3),
        n.Get(12),
        n.Get(17),
        "tcp",
        appPacketSize,
        DataRate(appRateToN10),
        "etsi014"
    );
    cryptographicApplications.Add(appN10);

    RegisterFlowMetaForApps(appN10,
                                "n0_to_n10",
                                10u,
                                11u,
                                appRateToN10,
                                relayPrioToN10);

    //////////////////////////////
    //////////////////////////

    // All three apps run simultaneously, so A5 really sees concurrent downstream demand.
    cryptographicApplications.Start(Seconds(appStartTime));
    cryptographicApplications.Stop(Seconds(appStopTime));


    ApplyRelayFlowProfilesToAllKms(n,
                               appRateToN6,
                               appRateToN8,
                               appRateToN10,
                               relayPrioToN6,
                               relayPrioToN8,
                               relayPrioToN10);
    


    Ipv4GlobalRoutingHelper::PopulateRoutingTables ();
    QLinkHelper.CreateTopologyGraph({controlSiteA, controlSiteB, controlSiteC, controlSiteD, controlSiteE, controlSiteF});
    QLinkHelper.PopulateRoutingTables();
    QLinkHelper.AddGraphs();

    //////////////////////////////////////
    ////         STATISTICS
    //////////////////////////////////////

    //Connect Traces for QKD Cryptographic Applications
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/Tx", MakeCallback(&SentPacket));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/Rx", MakeCallback(&ReceivedPacket));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/Mx", MakeCallback(&MissedSendPacketCall));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/TxSig", MakeCallback(&SentPacketSig));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/RxSig", MakeCallback(&ReceivedPacketSig));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/TxKMS", MakeCallback(&SentPacketToKMS));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDApp014/RxKMS", MakeCallback(&ReceivedPacketFromKMS));

    ////////////////////////6.1.26///////////
    // --- Buffer traces (QBuffer/SBuffer přes KMS BufferList) ---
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
    ////////////////////////////////////////

    // -------- SBuffer traces --------
    Config::Connect(
        "/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/$ns3::SBuffer/CurrentChange",
        MakeCallback(&OnSCurrentCtx));

    Config::Connect(
        "/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/$ns3::SBuffer/ThresholdChange",
        MakeCallback(&OnSThresholdCtx));

    Config::Connect(
        "/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/$ns3::SBuffer/SMmax_printChange",
        MakeCallback(&OnSCapCtx));
     ///////////////

    //Connect Traces for KM key statistics
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/KeyServed", MakeCallback(&KeyServed));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/QKDKeyGenerated", MakeCallback(&KeyGenerated));

    // rychlá kontrola, že ta cesta opravdu existuje:
    auto matches = Config::LookupMatches(
    "/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/ThresholdChange");
    std::cout << "Threshold matches: " << matches.GetN() << std::endl;

    if(trace){
        //if we need we can create pcap files
        AsciiTraceHelper ascii;
        p2p.EnableAsciiAll (ascii.CreateFileStream ("qkd_secoqc.tr"));
        p2p.EnablePcapAll ("qkd_secoqc");
        AnimationInterface anim ("qkd_secoqc.xml");  // where "animation.xml" is any arbitrary filename
    }

    Simulator::Stop (Seconds (simulationTime));
    Simulator::Run ();

    ////////////////////////Aggregate_summary statistics//////////////////////////
    //QBuffer::DumpAggregatesCsv("buffers_aggregate_summary.csv");
    std::ostringstream aggName;
    aggName << "results_agg/buffers_aggregate_summary"
        << "_sc-"   << scenario
        << "_enc-"  << encryptionType
        << "_auth-" << authenticationType
        << "_load-" << loadTag
        << "_sum-"  << totalOfferedRate
        << "_qThr-" << qThr
        << "_seed-" << seed
        << "_run-"  << rngRun
        << ".csv";

    QBuffer::DumpAggregatesCsv(aggName.str());

    /////////////////////////////12.3.
    std::ostringstream runSummaryName;
    runSummaryName << "results_agg/run_summary"
            << "_sc-"   << scenario
            << "_enc-"  << encryptionType
            << "_auth-" << authenticationType
            << "_load-" << loadTag
            << "_sum-"  << totalOfferedRate
            << "_qThr-" << qThr
            << "_seed-" << seed
            << "_run-"  << rngRun
            << ".csv";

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
            << "_sc-"   << scenario
            << "_enc-"  << encryptionType
            << "_auth-" << authenticationType
            << "_load-" << loadTag
            << "_sum-"  << totalOfferedRate
            << "_qThr-" << qThr
            << "_seed-" << seed
            << "_run-"  << rngRun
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
    //////////////////////////////////////////



    ///////////////////////////////////////////////// ./ns3 run "examples_secoqc --scenario=A2 --seed=101 --rngRun=1"  ///////////////
    ////////////////////////////////////////////////  ./ns3 run "examples_secoqc --scenario=A2 --encryptionType=1 --authenticationType=1 --seed=101 --rngRun=1" ///////////
    ///////////////////////////////////////////////  //(0-unencrypted, 1-OTP, 2-AES)                      1
    //////////////////////////////////////////////   //(0-unauthenticated, 1-VMAC, 2-MD5, 3-SHA1)         1

    ////////////////////////////////////       ./ns3 run "examples_secoqc --scenario=A0 --qThr=50000 --seed=101 --rngRun=1"

    //////////cap = 150 000   qThr = 50 / 100 / 125 tis.

    ////  ./ns3 run "examples_secoqc --scenario=A0 --qThr=50000 --qCap=250000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=100000 --qCap=250000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=125000 --qCap=250000 --seed=101 --rngRun=1"

    ////  ./ns3 run "examples_secoqc --scenario=A2 --qThr=50000 --qCap=250000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=100000 --qCap=250000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=125000 --qCap=250000 --seed=101 --rngRun=1"


    //////////////////////////

    ////  ./ns3 run "examples_secoqc --scenario=A0 --qThr=50000 --qCap=100000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=125000 --qCap=175000 --seed=101 --rngRun=1"

    ////  ./ns3 run "examples_secoqc --scenario=A2 --qThr=50000 --qCap=100000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=125000 --qCap=175000 --seed=101 --rngRun=1"

    ///////////////////////////////////

    ////  ./ns3 run "examples_secoqc --scenario=A0 --qThr=50000 --qCap=100000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=125000 --qCap=175000 --seed=101 --rngRun=1"

    ////  ./ns3 run "examples_secoqc --scenario=A2 --qThr=50000 --qCap=100000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=125000 --qCap=175000 --seed=101 --rngRun=1"

    ////  ./ns3 run "examples_secoqc --scenario=A4 --qThr=50000 --qCap=100000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A4 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A4 --qThr=125000 --qCap=175000 --seed=101 --rngRun=1"

    ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=50000 --qCap=100000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A5 --qThr=125000 --qCap=175000 --seed=101 --rngRun=1"

   ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=25000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A5 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"

   /*
            ./ns3 run "examples_secoqc --scenario=A0 --qThr=25000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A0 --qThr=62500 --qCap=150000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A0 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
   
   ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=25000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A2 --qThr=62500 --qCap=150000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A2 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"

   ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=25000 --qCap=150000 --seed=101 --rngRun=1"
    ///   ./ns3 run "examples_secoqc --scenario=A5 --qThr=62500 --qCap=150000 --seed=101 --rngRun=1"
   ///    ./ns3 run "examples_secoqc --scenario=A5 --qThr=100000 --qCap=150000 --seed=101 --rngRun=1"
   */



    //Finally print the graphs
    QLinkHelper.PrintGraphs();

    std::cout << "simTime:\t" << simulationTime << "\n";
    std::cout << "appStartTime:\t" << appStartTime << "\n";
    std::cout << "appStopTime:\t" << appStopTime << "\n";
    std::cout << "qkdStartTime:\t" << qkdStartTime << "\n";
    std::cout << "qkdStopTime:\t" << qkdStopTime << "\n";
    std::cout << "encryptionType:\t" << encryptionType << "\n";
    std::cout << "authenticationType:\t" << authenticationType << "\n";
    std::cout << "aesLifetime:\t" << aesLifetime << "\n";
    std::cout << "useCrypto:\t" << useCrypto << "\n";
    std::cout << "trace:\t" << trace << "\n";


    // --- dump ONLY "APPLICATION STATS" (i.e., Ratio()) into a file ---
    std::filesystem::create_directories("results");

    std::ostringstream fn;
    fn << "results/app_stats"
        << "_sc-" << scenario
        << "_enc-" << encryptionType
        << "_auth-" << authenticationType
        << "_load-" << loadTag
        << "_sum-"  << totalOfferedRate
        << "_qThr-" << qThr
        << "_seed-" << seed
        << "_run-" << rngRun
        << ".txt";

    std::ofstream out(fn.str(), std::ios::out | std::ios::trunc);
    if (!out.is_open())
    {
        NS_FATAL_ERROR("Cannot open stats output file: " << fn.str());
    }

    // redirect std::cout ONLY for Ratio()
    auto *oldBuf = std::cout.rdbuf(out.rdbuf());
    Ratio();
    std::cout.rdbuf(oldBuf);

    out.close();
    /////////////

    //////////6.1.26///////////////
    CloseBufferTraceFiles();
    CloseSBufferTraceFiles();
    /////////////////////////////////


    Ratio();
    Simulator::Destroy ();
}
