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
#include <vector>
#include <algorithm>
#include <set>
#include <iomanip>

#include <cctype>   // přidej k includes nahoře (kvůli std::isdigit)

//
#include "ns3/qkd-postprocessing-application.h"
#include "ns3/waypoint-mobility-model.h"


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
std::map<uint32_t, uint64_t> g_relayBorrowEventsByDstKm;

struct AppFlowMeta
{
    std::string flowLabel = "unknown";
    uint32_t dstNodeId = 0;
    uint32_t dstKmNodeId = 0;
    uint32_t configuredRateBps = 0;
    uint32_t priority = 0;
};

std::map<std::string, AppFlowMeta> g_appFlowMeta;      // appId -> flow metadata
std::map<std::string, AppFlowMeta> g_appCtxMeta;       // "nodeId:appIdx" -> flow metadata

std::map<std::string, std::string> g_flowKeyToTxAppId; // "flowLabel|dstKmNodeId" -> sender appId
std::map<std::string, std::string> g_rxAppIdToTxAppId; // receiver appId -> sender appId

static int
ExtractIndexLocal(const std::string& ctx, const std::string& token)
{
    auto p = ctx.find(token);
    if (p == std::string::npos)
    {
        return -1;
    }

    p += token.size();

    size_t e = p;
    while (e < ctx.size() && std::isdigit(static_cast<unsigned char>(ctx[e])))
    {
        ++e;
    }

    if (e == p)
    {
        return -1;
    }

    return std::stoi(ctx.substr(p, e - p));
}

static bool
ExtractNodeAndAppFromContext(const std::string& ctx, uint32_t& nodeId, uint32_t& appIdx)
{
    int n = ExtractIndexLocal(ctx, "/NodeList/");
    if (n < 0)
    {
        n = ExtractIndexLocal(ctx, "NodeList/");
    }

    int a = ExtractIndexLocal(ctx, "/ApplicationList/");
    if (a < 0)
    {
        a = ExtractIndexLocal(ctx, "ApplicationList/");
    }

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

static std::string
MakeFlowKey(const AppFlowMeta& meta)
{
    return meta.flowLabel + "|" + std::to_string(meta.dstKmNodeId);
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
    return meta;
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
    ////////////
    static bool onceServed = false;
    if (!onceServed) { std::cout << "[DBG] First KeyServed seen, appId=" << appId << " bits=" << amountInBits << "\n"; onceServed = true; }
    //////
    m_servedKeys[appId][keyId] += amountInBits;
}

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
    if (it == m_dataAppSent.end())
    {
        m_dataAppSent.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())));
    }
    else
    {
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void
MissedSendPacketCall(std::string context, const std::string& appId, Ptr<const Packet> p)
{
    RememberFlowMetaFromContext(context, appId);

    auto it = m_missedSendPacketCalls.find(appId);
    if (it == m_missedSendPacketCalls.end())
    {
        m_missedSendPacketCalls.insert(std::make_pair(appId, 1));
    }
    else
    {
        it->second++;
    }
}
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
    if (it == m_dataAppReveived.end())
    {
        m_dataAppReveived.insert(std::make_pair(canonicalAppId, std::make_pair(1, p->GetSize())));
    }
    else
    {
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

    //////////////
    static bool onceTxKms = false;
    if (!onceTxKms) { std::cout << "[DBG] First TxKMS seen, appId=" << appId << "\n"; onceTxKms = true; }
    //////////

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


static std::pair<uint32_t, uint32_t>
GetPacketStatsOrZero(const std::map<std::string, std::pair<uint32_t, uint32_t>>& m,
                     const std::string& appId)
{
    auto it = m.find(appId);
    if (it == m.end()) return std::make_pair(0u, 0u);
    return it->second;
}

static uint32_t
GetMissedCallsOrZero(const std::string& appId)
{
    auto it = m_missedSendPacketCalls.find(appId);
    return (it == m_missedSendPacketCalls.end()) ? 0u : it->second;
}

static uint64_t
GetServedKeyBitsForApp(const std::string& appId)
{
    uint64_t total = 0;
    auto it = m_servedKeys.find(appId);
    if (it == m_servedKeys.end()) return total;

    for (const auto& kv : it->second)
    {
        total += kv.second;
    }
    return total;
}

static std::vector<std::string>
CollectAppIdsForSummary()
{
    std::set<std::string> ids;

    // Use only sender-side application IDs.
    // Receiver-side IDs would create duplicated rows and broken availability metrics.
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

static void
CollectRelayBorrowStatsFromAllKms(const NodeContainer& nodes)
{
    g_relayBorrowedBitsByDstKm.clear();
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

                const uint64_t borrowedBits =
                    kms->GetRelayBorrowedBitsForDst(meta.dstKmNodeId);

                const uint64_t borrowEvents =
                    kms->GetRelayBorrowEventsForDst(meta.dstKmNodeId);

                g_relayBorrowedBitsByDstKm[meta.dstKmNodeId] += borrowedBits;
                g_relayBorrowEventsByDstKm[meta.dstKmNodeId] += borrowEvents;

                if (borrowedBits > 0 || borrowEvents > 0)
                {
                    std::cout << "[SECOQC-COLLECT-BORROW]"
                              << " node=" << node->GetId()
                              << " dstKm=" << meta.dstKmNodeId
                              << " borrowedBits=" << borrowedBits
                              << " borrowEvents=" << borrowEvents
                              << std::endl;
                }
            }
        }
    }

    for (const auto& kv : g_relayBorrowedBitsByDstKm)
    {
        const uint32_t dstKm = kv.first;
        std::cout << "[SECOQC-COLLECT-TOTAL]"
                  << " dstKm=" << dstKm
                  << " borrowedBits=" << g_relayBorrowedBitsByDstKm[dstKm]
                  << " borrowEvents=" << g_relayBorrowEventsByDstKm[dstKm]
                  << std::endl;
    }
}

static void
DumpBasicResultsAggCsv(const std::string& scenario,
                       const std::string& trafficMode,
                       uint32_t seed,
                       uint32_t rngRun,
                       uint32_t encryptionType,
                       uint32_t authenticationType,
                       double appStartTime,
                       double appStopTime,
                       uint32_t relayBorrowBatchCapBits,
                       uint32_t numberOfKeyToFetchFromKMS)
{
    std::filesystem::create_directories("results_agg");

    std::ostringstream suffix;
    suffix << "sc-" << scenario
       << "_tm-" << trafficMode
       << "_enc-" << encryptionType
       << "_auth-" << authenticationType
       << "_cap-" << relayBorrowBatchCapBits
       << "_fetch-" << numberOfKeyToFetchFromKMS
       << "_seed-" << seed
       << "_run-" << rngRun;

    const std::string perFile = "results_agg/per_app_summary_" + suffix.str() + ".csv";
    const std::string runFile = "results_agg/run_summary_" + suffix.str() + ".csv";

    const std::vector<std::string> appIds = CollectAppIdsForSummary();

    uint64_t totalAppPacketsSent = 0;
    uint64_t totalAppBytesSent = 0;
    uint64_t totalAppPacketsReceived = 0;
    uint64_t totalAppBytesReceived = 0;
    uint64_t totalMissedCalls = 0;
    uint64_t totalServedKeyBits = 0;
    uint64_t totalRelayBorrowedBits = 0;
    uint64_t totalBorrowEventsCount = 0;

    double availabilitySum = 0.0;
    double availabilitySqSum = 0.0;
    double blockedSum = 0.0;
    double minAvailability = 1.0;
    uint32_t availabilityCount = 0;

    std::ofstream per(perFile, std::ios::out | std::ios::trunc);
    if (!per.is_open())
    {
        NS_FATAL_ERROR("Cannot open per-app summary file: " << perFile);
    }

    per << std::fixed << std::setprecision(6);

    per << "scenario;trafficMode;appId;"
        << "flowLabel;dstNodeId;dstKmNodeId;configuredRateBps;priority;"
        << "appDataPacketsSent;appDataBytesSent;"
        << "appDataPacketsReceived;appDataBytesReceived;"
        << "missedSendCalls;offeredSendCalls;availability;blockedRatio;servedKeyBits;"
        << "appKmPacketsSent;appKmBytesSent;"
        << "appKmPacketsReceived;appKmBytesReceived;"
        << "relayBorrowedBits;borrowEventsCount\n";

    for (const auto& appId : appIds)
    {
        const auto appTx = GetPacketStatsOrZero(m_dataAppSent, appId);
        const auto appRx = GetPacketStatsOrZero(m_dataAppReveived, appId);
        const auto kmTx = GetPacketStatsOrZero(m_dataKmSent, appId);
        const auto kmRx = GetPacketStatsOrZero(m_dataKmReceived, appId);

        const uint32_t missed = GetMissedCallsOrZero(appId);
        const uint64_t offeredSendCalls =
            static_cast<uint64_t>(appTx.first) + static_cast<uint64_t>(missed);

        const uint64_t servedBits = GetServedKeyBitsForApp(appId);
        const AppFlowMeta meta = GetFlowMetaOrDefault(appId);

        const uint64_t relayBorrowedBits =
            (meta.dstKmNodeId > 0)
                ? g_relayBorrowedBitsByDstKm[meta.dstKmNodeId]
                : 0ull;

        const uint64_t borrowEventsCount =
            (meta.dstKmNodeId > 0)
                ? g_relayBorrowEventsByDstKm[meta.dstKmNodeId]
                : 0ull;

        const double availability =
            (offeredSendCalls > 0)
                ? static_cast<double>(appTx.first) / static_cast<double>(offeredSendCalls)
                : 0.0;

        const double blockedRatio =
            (offeredSendCalls > 0)
                ? static_cast<double>(missed) / static_cast<double>(offeredSendCalls)
                : 0.0;

        per << scenario << ";"
            << trafficMode << ";"
            << appId << ";"
            << meta.flowLabel << ";"
            << meta.dstNodeId << ";"
            << meta.dstKmNodeId << ";"
            << meta.configuredRateBps << ";"
            << meta.priority << ";"
            << appTx.first << ";"
            << appTx.second << ";"
            << appRx.first << ";"
            << appRx.second << ";"
            << missed << ";"
            << offeredSendCalls << ";"
            << availability << ";"
            << blockedRatio << ";"
            << servedBits << ";"
            << kmTx.first << ";"
            << kmTx.second << ";"
            << kmRx.first << ";"
            << kmRx.second << ";"
            << relayBorrowedBits << ";"
            << borrowEventsCount << "\n";

        totalAppPacketsSent += appTx.first;
        totalAppBytesSent += appTx.second;
        totalAppPacketsReceived += appRx.first;
        totalAppBytesReceived += appRx.second;
        totalMissedCalls += missed;
        totalServedKeyBits += servedBits;
        totalRelayBorrowedBits += relayBorrowedBits;
        totalBorrowEventsCount += borrowEventsCount;

        if (offeredSendCalls > 0)
        {
            availabilitySum += availability;
            availabilitySqSum += availability * availability;
            blockedSum += blockedRatio;
            minAvailability = std::min(minAvailability, availability);
            availabilityCount++;
        }
    }

    per.close();

    if (availabilityCount == 0)
    {
        minAvailability = 0.0;
    }

    const double appDuration = std::max(0.0, appStopTime - appStartTime);
    const double goodputBps =
        (appDuration > 0.0)
            ? static_cast<double>(totalAppBytesReceived) * 8.0 / appDuration
            : 0.0;

    const double availabilityMean =
        (availabilityCount > 0)
            ? availabilitySum / static_cast<double>(availabilityCount)
            : 0.0;

    const double blockedMean =
        (availabilityCount > 0)
            ? blockedSum / static_cast<double>(availabilityCount)
            : 0.0;

    const double availabilityJain =
        (availabilityCount > 0 && availabilitySqSum > 0.0)
            ? (availabilitySum * availabilitySum) /
              (static_cast<double>(availabilityCount) * availabilitySqSum)
            : 0.0;

    std::ofstream run(runFile, std::ios::out | std::ios::trunc);
    if (!run.is_open())
    {
        NS_FATAL_ERROR("Cannot open run summary file: " << runFile);
    }

    run << std::fixed << std::setprecision(6);

    run << "scenario;trafficMode;seed;rngRun;flowCount;appDurationSec;"
        << "appPacketsSent;appPacketsReceived;"
        << "appBytesSent;appDataBytesReceived;appDataBitsReceived;"
        << "missedSendCalls;goodputBps;totalServedKeyBits;"
        << "appAvailabilityMin;appAvailabilityMean;appAvailabilityJain;"
        << "appBlockedRatioMean;totalRelayBorrowedBits;totalBorrowEventsCount\n";

    run << scenario << ";"
        << trafficMode << ";"
        << seed << ";"
        << rngRun << ";"
        << appIds.size() << ";"
        << appDuration << ";"
        << totalAppPacketsSent << ";"
        << totalAppPacketsReceived << ";"
        << totalAppBytesSent << ";"
        << totalAppBytesReceived << ";"
        << (totalAppBytesReceived * 8ull) << ";"
        << totalMissedCalls << ";"
        << goodputBps << ";"
        << totalServedKeyBits << ";"
        << minAvailability << ";"
        << availabilityMean << ";"
        << availabilityJain << ";"
        << blockedMean << ";"
        << totalRelayBorrowedBits << ";"
        << totalBorrowEventsCount << "\n";

    run.close();

    std::cout << "[RESULTS-AGG] wrote " << runFile << std::endl;
    std::cout << "[RESULTS-AGG] wrote " << perFile << std::endl;
}





//////////////////////////////////6.1.26//////////////////////////////////////
//#include <cctype>   // přidej k includes nahoře (kvůli std::isdigit)

// ---- Buffer trace CSV outputs ----
static std::ofstream g_bufMq;
static std::ofstream g_bufThr;
static std::ofstream g_bufCap;
static std::ofstream g_bufKai;
static std::ofstream g_bufEwma;
static std::ofstream g_bufServe;

// Separate SBuffer trace CSV outputs (LOCAL/RELAY S-buffer view)
static std::ofstream g_sbufMq;
static std::ofstream g_sbufThr;
static std::ofstream g_sbufCap;
static std::ofstream g_sbufKai;
static std::ofstream g_sbufEwma;

////leo
static std::ofstream g_skr;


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

    //leo
    g_skr.open("results/" + prefix + "_SKR.csv", std::ios::out | std::ios::trunc);
    g_skr << "tSec,linkTag,d_km,el_deg,skr_kbps,skr_bps\n";


    g_bufMq   << "tSec,nodeId,appId,bufIdx,levelBits,ctx\n";
    g_bufThr  << "tSec,nodeId,appId,bufIdx,thrBits,ctx\n";
    g_bufCap  << "tSec,nodeId,appId,bufIdx,capBits,ctx\n";
    g_bufKai  << "tSec,nodeId,appId,bufIdx,kai,ctx\n";
    g_bufEwma << "tSec,nodeId,appId,bufIdx,ewmaDelta,ctx\n";
    g_bufServe<< "tSec,nodeId,appId,bufIdx,allowed,bitsRequested,levelBits,thrBits,ctx\n";
}

static void OpenSBufferTraceFiles(const std::string& prefix)
{
    std::filesystem::create_directories("results");

    g_sbufMq.open  ("results/" + prefix + "_Mq.csv",   std::ios::out | std::ios::trunc);
    g_sbufThr.open ("results/" + prefix + "_Mthr.csv", std::ios::out | std::ios::trunc);
    g_sbufCap.open ("results/" + prefix + "_Mcap.csv", std::ios::out | std::ios::trunc);
    g_sbufKai.open ("results/" + prefix + "_Kai.csv",  std::ios::out | std::ios::trunc);
    g_sbufEwma.open("results/" + prefix + "_Ewma.csv", std::ios::out | std::ios::trunc);

    g_sbufMq   << "tSec,nodeId,appId,bufIdx,levelBits,ctx\n";
    g_sbufThr  << "tSec,nodeId,appId,bufIdx,thrBits,ctx\n";
    g_sbufCap  << "tSec,nodeId,appId,bufIdx,capBits,ctx\n";
    g_sbufKai  << "tSec,nodeId,appId,bufIdx,kai,ctx\n";
    g_sbufEwma << "tSec,nodeId,appId,bufIdx,ewmaDelta,ctx\n";
}

static void CloseBufferTraceFiles()
{
    if (g_bufMq.is_open()) g_bufMq.close();
    if (g_bufThr.is_open()) g_bufThr.close();
    if (g_bufCap.is_open()) g_bufCap.close();
    if (g_bufKai.is_open()) g_bufKai.close();
    if (g_bufEwma.is_open()) g_bufEwma.close();
    if (g_bufServe.is_open()) g_bufServe.close();

    ///leo
    if (g_skr.is_open()) g_skr.close();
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
    g_bufMq << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
            << levelBits << "," << CsvEscape(ctx) << "\n";
}

static void OnThresholdCtx(std::string ctx, uint32_t thrBits)
{
    if (!g_bufThr.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufThr << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
             << thrBits << "," << CsvEscape(ctx) << "\n";
}

static void OnCapCtx(std::string ctx, uint32_t capBits)
{
    if (!g_bufCap.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufCap << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
             << capBits << "," << CsvEscape(ctx) << "\n";
}

static void OnKaiCtx(std::string ctx, double kai)
{
    if (!g_bufKai.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufKai << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
             << kai << "," << CsvEscape(ctx) << "\n";
}

static void OnEwmaCtx(std::string ctx, double ewmaDelta)
{
    if (!g_bufEwma.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufEwma << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
              << ewmaDelta << "," << CsvEscape(ctx) << "\n";
}

static void OnSCurrentCtx(std::string ctx, uint32_t levelBits)
{
    if (!g_sbufMq.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufMq << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
             << levelBits << "," << CsvEscape(ctx) << "\n";
}

static void OnSThresholdCtx(std::string ctx, uint32_t thrBits)
{
    if (!g_sbufThr.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufThr << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
              << thrBits << "," << CsvEscape(ctx) << "\n";
}

static void OnSCapCtx(std::string ctx, uint32_t capBits)
{
    if (!g_sbufCap.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufCap << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
              << capBits << "," << CsvEscape(ctx) << "\n";
}

static void OnSKaiCtx(std::string ctx, double kai)
{
    if (!g_sbufKai.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufKai << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
              << kai << "," << CsvEscape(ctx) << "\n";
}

static void OnSEwmaCtx(std::string ctx, double ewmaDelta)
{
    if (!g_sbufEwma.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_sbufEwma << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
               << ewmaDelta << "," << CsvEscape(ctx) << "\n";
}

static void OnServeDecisionCtx(std::string ctx, bool allowed,
                              uint32_t bitsRequested, uint32_t levelBits, uint32_t thrBits)
{
    if (!g_bufServe.is_open()) return;
    int n,a,b; ParseCtx(ctx,n,a,b);
    g_bufServe << Simulator::Now().GetSeconds() << "," << n << "," << a << "," << b << ","
               << (allowed ? 1 : 0) << ","
               << bitsRequested << "," << levelBits << "," << thrBits << ","
               << CsvEscape(ctx) << "\n";
}


//////////////////////////////////////////////////////////////////////////////
// ---------------- GS–LEO SKR (post-processing) ----------------
// Configurable through CLI in main().
static double g_EminDeg  = 12.0;   // elevation mask [deg]
static double g_SmaxKbps = 20.0;   // SKR saturation [kbps]
static double g_SkrDt    = 1.0;    // update period [s]

// SKR runtime mode.
// 0 = geometry-based GS-LEO model,
// 1 = constant debug profile,
// 2 = ramp debug profile,
// 3 = step debug profile.
static int g_skrMode = 0;

// Distance-to-SKR model used only when g_skrMode == 0.
// 0 = legacy piecewise exponential model,
// 1 = regression-calibrated exponential model used in the dissertation.
static int g_skrDistanceModel = 1;

// Optional debug floor. Use 0 for final physical runs.
static uint64_t g_skrFloorBps = 0;

static uint64_t
SkrProfileBps(double t)
{
    // 1) CONST: always 10 kbps.
    if (g_skrMode == 1)
    {
        return 10000;
    }

    // 2) RAMP: linearly from 20 kbps to 0 over 500 s.
    if (g_skrMode == 2)
    {
        double x = 20000.0 * (1.0 - t / 500.0);
        if (x < 0.0)
        {
            x = 0.0;
        }
        return static_cast<uint64_t>(std::llround(x));
    }

    // 3) STEP: 10 kbps (0-200), 0 (200-260), 10 kbps (260-500).
    if (g_skrMode == 3)
    {
        if (t < 200.0)
        {
            return 10000;
        }
        if (t < 260.0)
        {
            return 0;
        }
        return 10000;
    }

    return 0;
}

static const double DEG = 180.0 / M_PI;

// Elevation GS->LEO in degrees (ECEF -> local ENU at GS).
static double
ComputeElevationDeg(const Vector& r_gs, const Vector& r_sat)
{
    double lon = std::atan2(r_gs.y, r_gs.x);
    double rxy = std::hypot(r_gs.x, r_gs.y);
    double lat = std::atan2(r_gs.z, rxy);

    double sl = std::sin(lat);
    double cl = std::cos(lat);
    double so = std::sin(lon);
    double co = std::cos(lon);

    auto dot = [](const Vector& a, const Vector& b)
    {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    };

    Vector dr(r_sat.x - r_gs.x, r_sat.y - r_gs.y, r_sat.z - r_gs.z);
    Vector E(-so,  co, 0.0);
    Vector N(-sl * co, -sl * so, cl);
    Vector U( cl * co,  cl * so, sl);

    double e = dot(dr, E);
    double n = dot(dr, N);
    double u = dot(dr, U);

    return std::atan2(u, std::hypot(e, n)) * DEG;
}

// GS-LEO distance in km from ECEF positions.
static inline double
DistanceKm(const Vector& a, const Vector& b)
{
    return std::sqrt(std::pow(a.x - b.x, 2) +
                     std::pow(a.y - b.y, 2) +
                     std::pow(a.z - b.z, 2)) / 1000.0;
}

static double
ClampSkrKbps(double skrKbps)
{
    if (!std::isfinite(skrKbps) || skrKbps < 0.0)
    {
        skrKbps = 0.0;
    }

    if (skrKbps > g_SmaxKbps)
    {
        skrKbps = g_SmaxKbps;
    }

    return skrKbps;
}

// Legacy piecewise exponential model.
// Calibrated to 12.6 kbps at 500 km, 2.88 kbps at 1000 km,
// and 0.6 kbps at 2000 km. Kept for backward compatibility.
static double
KeyRateKbpsFromDistanceKmPiecewiseLegacy(double d_km)
{
    double S = 0.0;

    if (d_km <= 1000.0)
    {
        const double K0 = 12.6;
        const double a1 = 0.0029518130396;
        S = K0 * std::exp(-a1 * (d_km - 500.0));
    }
    else
    {
        const double K1 = 2.88;
        const double a2 = 0.0015686159179;
        S = K1 * std::exp(-a2 * (d_km - 1000.0));
    }

    return ClampSkrKbps(S);
}

// Regression-calibrated exponential GS-LEO SKR surrogate.
// This is the runtime model described in Chapter 5.
// ln(K) = beta0 + beta1 * (d - d0),
// where K is in kbps and d is in km.
static double
KeyRateKbpsFromDistanceKmRegression(double d_km)
{
    const double d0 = 500.0;
    const double beta0 = 2.3361;
    const double beta1 = -1.9638e-3;

    double S = std::exp(beta0 + beta1 * (d_km - d0));

    return ClampSkrKbps(S);
}

// Dispatcher used by the geometry-based GS-LEO mode.
// This keeps the old model available and adds the regression model
// without changing the rest of the SKR update code.
static double
KeyRateKbpsFromDistanceKm(double d_km)
{
    if (g_skrDistanceModel == 1)
    {
        return KeyRateKbpsFromDistanceKmRegression(d_km);
    }

    return KeyRateKbpsFromDistanceKmPiecewiseLegacy(d_km);
}
/*
// ---------------- GS–LEO SKR (post-processing) ----------------
// nastavitelné přes CLI (viz níže v main)
static double g_EminDeg  = 12.0;   // elev. mask [deg] 12.0
static double g_SmaxKbps = 20.0;   // saturace [kbps]
static double g_SkrDt    = 1.0;    // update period [s]

/////////////////////////////// new
// 0 = GEOM (současný model), 1 = CONST, 2 = RAMP, 3 = STEP
static int g_skrMode = 0;           // pro debug dej 1 (CONST), pro geometrii dej 0
static uint64_t g_skrFloorBps = 0;  // pro debug můžeš dát 1..10, aby nikdy nebyla 0

static uint64_t SkrProfileBps(double t)
{
  // 1) CONST: vždy 10 kbps
  if (g_skrMode == 1) return 10000;

  // 2) RAMP: lineárně z 20 kbps na 0 za 500 s
  if (g_skrMode == 2)
  {
    double x = 20000.0 * (1.0 - t/500.0);
    if (x < 0.0) x = 0.0;
    return (uint64_t) llround(x);
  }

  // 3) STEP: 10 kbps (0–200), 0 (200–260), 10 kbps (260–500)
  if (g_skrMode == 3)
  {
    if (t < 200.0) return 10000;
    if (t < 260.0) return 0;
    return 10000;
  }

  return 0;
}
////////////////////

static const double DEG = 180.0 / M_PI;

// Elevace GS->LEO v ° (ECEF -> lokální ENU v GS)
static double ComputeElevationDeg(const Vector& r_gs, const Vector& r_sat)
{
    double lon = std::atan2(r_gs.y, r_gs.x);
    double rxy = std::hypot(r_gs.x, r_gs.y);
    double lat = std::atan2(r_gs.z, rxy);

    double sl = std::sin(lat), cl = std::cos(lat);
    double so = std::sin(lon), co = std::cos(lon);

    auto dot = [](const Vector& a, const Vector& b){ return a.x*b.x + a.y*b.y + a.z*b.z; };

    Vector dr(r_sat.x - r_gs.x, r_sat.y - r_gs.y, r_sat.z - r_gs.z);
    Vector E(-so,  co, 0.0);
    Vector N(-sl*co, -sl*so, cl);
    Vector U( cl*co,  cl*so, sl);

    double e = dot(dr, E), n = dot(dr, N), u = dot(dr, U);
    return std::atan2(u, std::hypot(e, n)) * DEG;
}

// Vzdálenost GS–LEO v km (z ECEF)
static inline double DistanceKm(const Vector& a, const Vector& b)
{
    return std::sqrt( std::pow(a.x-b.x,2) + std::pow(a.y-b.y,2) + std::pow(a.z-b.z,2) ) / 1000.0;
}

// Kusová exponenciála kalibrovaná na 12.6 kbps@500 km, 2.88@1000, 0.6@2000 + saturace
static double KeyRateKbpsFromDistanceKm(double d_km)
{
    double S;

    if (d_km <= 1000.0) {
        const double K0 = 12.6;
        const double a1 = 0.0029518130396;
        S = K0 * std::exp(-a1 * (d_km - 500.0));
    } else {
        const double K1 = 2.88;
        const double a2 = 0.0015686159179;
        S = K1 * std::exp(-a2 * (d_km - 1000.0));
    }

    if (S < 0.0) S = 0.0;
    if (S > g_SmaxKbps) S = g_SmaxKbps;
    return S;
}*/

////////////////////
// 0 = GEOM (současný model), 1 = CONST, 2 = RAMP, 3 = STEP
//static int g_skrMode = 1;

// pro debug (abychom se vyhnuli dělení nulou v PP scheduleru)
// v reálném GS–LEO režimu to bude 0, ale na debug nech 1–10 bps.
//static uint64_t g_skrFloorBps = 1;

/*static uint64_t SkrProfileBps(double t)
{
  // 1) CONST: vždy 10 kbps
  if (g_skrMode == 1) return 10000;

  // 2) RAMP: lineárně z 20 kbps na 0 za 500 s
  if (g_skrMode == 2)
  {
    double x = 20000.0 * (1.0 - t/500.0);
    if (x < 0) x = 0;
    return (uint64_t) llround(x);
  }

  // 3) STEP: 10 kbps (0–200), 0 (200–260), 10 kbps (260–500)
  if (g_skrMode == 3)
  {
    if (t < 200.0) return 10000;
    if (t < 260.0) return 0;
    return 10000;
  }

  return 0;
}*/
////////////////////


// Periodická aktualizace SKR: cílení na QKDPostprocessingApplication + SetKeyRate (fungující pattern z tvého SDN runneru)
static void StepKeyRateDynamicPP(Ptr<QKDPostprocessingApplication> ppMaster,
                                Ptr<QKDPostprocessingApplication> ppSlave,
                                Ptr<Node> gsNode, Ptr<Node> leoNode,
                                const std::string& linkTag)
{
    Vector gsPos  = gsNode->GetObject<MobilityModel>()->GetPosition();
    Vector leoPos = leoNode->GetObject<MobilityModel>()->GetPosition();

    //double d_km   = DistanceKm(gsPos, leoPos);
    //double el_deg = ComputeElevationDeg(gsPos, leoPos);

    //double skr_kbps = (el_deg >= g_EminDeg) ? KeyRateKbpsFromDistanceKm(d_km) : 0.0;
    //uint64_t skr_bps = static_cast<uint64_t>(std::llround(skr_kbps * 1000.0));

    ///////////////new
    double d_km   = DistanceKm(gsPos, leoPos);
    double el_deg = ComputeElevationDeg(gsPos, leoPos);

    double t = Simulator::Now().GetSeconds();
    double tEff = t;
    if (linkTag == "PP_8-10") tEff += 60.0;   // posun profilu jen pro druhý link

    uint64_t skr_bps = 0;
    double skr_kbps  = 0.0;

    if (g_skrMode == 0)
    {
        // GEOM: elevation mask + distance mapping (tady tEff nemá vliv)
        skr_kbps = (el_deg >= g_EminDeg) ? KeyRateKbpsFromDistanceKm(d_km) : 0.0;
        skr_bps  = static_cast<uint64_t>(llround(skr_kbps * 1000.0));
    }
    else
    {
        // DEBUG profile: bez geometrie (tady tEff posune druhý link)
        skr_bps  = SkrProfileBps(tEff);
        skr_kbps = skr_bps / 1000.0;
    }

    // volitelný debug floor (aby nebyla nikdy 0)
    if (skr_bps == 0 && g_skrFloorBps > 0)
    {
        skr_bps  = g_skrFloorBps;
        skr_kbps = skr_bps / 1000.0;
    }
    /////////////////

    // klíčové: setter (typicky řeší i reschedule interních eventů)
    ppMaster->SetKeyRate(DataRate(skr_bps), skr_bps);
    ppSlave->SetKeyRate(DataRate(skr_bps), skr_bps);

    if (g_skr.is_open())
    {
        g_skr << Simulator::Now().GetSeconds() << ","
              << linkTag << ","
              << d_km << ","
              << el_deg << ","
              << skr_kbps << ","
              << skr_bps << "\n";
    }

    Simulator::Schedule(Seconds(g_SkrDt), &StepKeyRateDynamicPP,
                        ppMaster, ppSlave, gsNode, leoNode, linkTag);
}



static void
ApplyScenarioDefaults(const std::string& scenario,
                      uint32_t qMin, uint32_t qThr, uint32_t qCap,
                      uint32_t sMin, uint32_t sThr, uint32_t sCap,
                      uint32_t relayBorrowBatchCapBits,
                      uint32_t relayBorrowTriggerBandBits)
{
    // ---------------- QBuffer base ----------------
    Config::SetDefault("ns3::QBuffer::Threshold",        UintegerValue(qThr));
    Config::SetDefault("ns3::QBuffer::MaxThresholdCap",  UintegerValue(qCap));

    Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(false));
    Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(2));
    Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));

    Config::SetDefault("ns3::QBuffer::RelayFeedFrac",        DoubleValue(0.30));
    Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits", UintegerValue(8192));

    // ---------------- SBuffer base ----------------
    Config::SetDefault("ns3::SBuffer::SMinimal",         UintegerValue(sMin));
    Config::SetDefault("ns3::SBuffer::SThreshold",       UintegerValue(sThr));
    Config::SetDefault("ns3::SBuffer::SMaxThresholdCap", UintegerValue(sCap));

    Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));

    // ---------------- KMS base ----------------
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPathTargetPropagation",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayBorrowTicket",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerRecommendation",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerCoordinator",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourceWinnerDebugLog",
                       BooleanValue(false));
    Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourcePathFeasibilityProbe",
                       BooleanValue(false));

    // ================= Scenarios =================

    if (scenario == "A0")
    {
        // Static threshold baseline
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    }
    else if (scenario == "A1")
    {
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(1));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(2048));

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
    }
    else if (scenario == "A2")
    {
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EwmaAlpha",              DoubleValue(0.50));
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(3));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
    }
    else if (scenario == "A3")
    {
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qMin));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));
    }
    else if (scenario == "A20")
    {
        // A20 NeedScore + cached path feedback + bounded source-coordinated path borrowing
        Config::SetDefault("ns3::QBuffer::Threshold",               UintegerValue(qThr));
        Config::SetDefault("ns3::QBuffer::MaxThresholdCap",         UintegerValue(qCap));
        Config::SetDefault("ns3::QBuffer::EnforceThreshold",        BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableKai",               BooleanValue(false));
        Config::SetDefault("ns3::QBuffer::EnableEwma",              BooleanValue(false));

        Config::SetDefault("ns3::QBuffer::RelayFeedFrac",        DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::RelayAuthReserveBits", UintegerValue(8192));

        Config::SetDefault("ns3::SBuffer::SThreshold",               UintegerValue(sThr));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(false));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayAwareFill",
                           BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableMultiDownstreamSelection",
                           BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayBorrowOnlyBelowThreshold",
                           BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayPathTargetPropagation",
                           BooleanValue(true));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayBorrowTicket",
                           BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::PeriodicRelayBorrowTicketPeriodSec",
                           DoubleValue(10.0));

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
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableSourcePathFeasibilityProbe",
                           BooleanValue(true));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceProbeTopK",
                           UintegerValue(2));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceProbeWaitSec",
                           DoubleValue(0.05));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::SourceProbeRequiredFeasibilityFrac",
                           DoubleValue(1.0));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowBatchCapBits",
                           UintegerValue(relayBorrowBatchCapBits));

        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelaySinglePulseCapBits",
                           UintegerValue(4096));
        //Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                           //UintegerValue(0));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowTriggerBandBits",
                   UintegerValue(relayBorrowTriggerBandBits));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowRearmBandBits",
                           UintegerValue(4096));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayEmergencyStreakMin",
                           UintegerValue(2));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayFeederBorrowCooldownSec",
                           DoubleValue(10.0));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::RelayBorrowCooldownSec",
                           DoubleValue(4.0));

        // Disable older helper mechanisms so A20 stays clean.
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnablePeriodicRelayWinnerOverlay",
                           BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayWinnerLease",
                           BooleanValue(false));
        Config::SetDefault("ns3::QKDKeyManagerSystemApplication::EnableRelayContentionEpoch",
                           BooleanValue(false));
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
    }
    else
    {
        NS_FATAL_ERROR("Unknown scenario=" << scenario << ". Use A0, A1, A2, A3, or A20.");
    }
}

struct SecoqcLeoFlowConfig
{
    std::string flowLabel;
    uint32_t srcQkdNodeId = 0;
    uint32_t dstQkdNodeId = 0;
    uint32_t srcCtlNodeId = 0;
    uint32_t dstCtlNodeId = 0;
    uint32_t dstKmNodeId = 0;
    uint32_t rateBps = 0;
    uint32_t priority = 1;
    uint16_t port = 8081;
};

static void
ApplySecoqcLeoFlowProfilesToAllKms(const NodeContainer& n,
                                   const std::vector<SecoqcLeoFlowConfig>& flows)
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
                if (flow.dstKmNodeId == 0 || flow.rateBps == 0)
                {
                    continue;
                }

                kms->SetRelayFlowProfile(flow.dstKmNodeId,
                                         flow.rateBps,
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

//////////////////////////////2>&1 | tee output.txt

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
    uint16_t appStartTime = 80;   ///Pass-window (viditelnost) - 80 - 440
    uint16_t appStopTime = 440;   ///Full intermittent 10 - 490
    uint16_t qkdStartTime = 0;
    uint16_t qkdStopTime = 500;
    uint32_t authenticationType = 1; //0-unauthenticated, 1-VMAC, 2,3-MD5,SHA1
    uint32_t encryptionType = 2; //0-unencrypted, 1-OTP, 2-AES256
    uint32_t numberOfKeyToFetchFromKMS = 3;
    uint32_t aesLifetime = 10000; //In bytes! 64GB = 68719476736B   /////LEO 64 000 / 256 000 / 1 000 000
    uint32_t keyBufferLengthEncryption = 3;
    uint32_t keyBufferLengthAuthentication = 6;
    uint32_t useCrypto = 1;
    NS_LOG_DEBUG(appHoldTime);
    NS_LOG_DEBUG(simulationTime);
    NS_LOG_DEBUG(encryptionType);
    NS_LOG_DEBUG(numberOfKeyToFetchFromKMS);
    NS_LOG_DEBUG(aesLifetime);
    NS_LOG_DEBUG(keyBufferLengthEncryption);
    NS_LOG_DEBUG(authenticationType);
    NS_LOG_DEBUG(keyBufferLengthAuthentication);
    NS_LOG_DEBUG(useCrypto);

    uint32_t appRate = 200000; //In bps     10 000 / 50 000 - 100 000 / 200 000  LEO 200 000
    uint32_t appPacketSize =  800; //In bytes
    uint32_t ppKeyRate = 10000; //In bps
    uint32_t ppKeySize = 256; //In bytes 8192
    uint32_t ppPacketSize = 100; //In bytes 100
    uint32_t ppRate = 65000; //1000
    NS_LOG_DEBUG(appRate);
    NS_LOG_DEBUG(appPacketSize);
    NS_LOG_DEBUG(ppKeyRate);
    NS_LOG_DEBUG(ppKeySize);
    NS_LOG_DEBUG(ppPacketSize);
    NS_LOG_DEBUG(ppRate);

    bool trace = false;
    n.Create (18);

    ////////////////////////////////////////////////////////./ns3 run "scratch/examples_secoqc_leo.cc --rngRun=2"
    ///////////////////////////////

    //uint32_t stream = 15;
    uint32_t rngRun = 1;
    uint32_t seed = 100;

    // Configure command line parameters
    CommandLine cmd;

    ///////////////////////////////////////////////////////////////NASTAVOVAT/////////////////////////////

    ///A0=static+block,
    ///A1=KAI(no EWMA),
    ///A2=KAI+EWMA,
    ///A3=no-threshold,
    ///A20=NeedScore + cached path feedback + bounded path borrowing

    std::string scenario = "A0";
    std::string trafficMode = "single"; // single / multi

    bool enableGsLeoSkr = true;

    // QBuffer parameters
    uint32_t qMin = 1024;
    uint32_t qThr = 100000;
    uint32_t qCap = 150000;

    // SBuffer parameters
    uint32_t sMin = 0;
    uint32_t sThr = 32000;
    uint32_t sCap = 40000;

    uint32_t qbufMax = 250000;
    uint32_t rbufMax = 256000;

    uint32_t relayBorrowBatchCapBits = 10240;
    uint32_t relayBorrowTriggerBandBits = 0;

    uint32_t appRateNear = 20000;
    uint32_t appRateMid  = 50000;
    uint32_t appRateFar  = appRate;

    uint32_t relayPrioNear = 1;
    uint32_t relayPrioMid  = 2;
    uint32_t relayPrioFar  = 3;

    cmd.AddValue("scenario",
                 "Scenario: A0, A1, A2, A3, A20",
                 scenario);

    cmd.AddValue("trafficMode",
                 "Traffic mode: single or multi",
                 trafficMode);

    cmd.AddValue("enableGsLeoSkr",
                 "Enable time-varying GS-LEO SKR on PP links 0-2 and 8-10",
                 enableGsLeoSkr);

    cmd.AddValue("skrDt",
                 "GS-LEO SKR update period [s]",
                 g_SkrDt);

    cmd.AddValue("eminDeg",
                 "Elevation mask [deg]",
                 g_EminDeg);

    cmd.AddValue("smaxKbps",
                 "SKR saturation [kbps]",
                 g_SmaxKbps);

    cmd.AddValue("skrMode",
                 "SKR mode: 0=geometry, 1=const, 2=ramp, 3=step",
                 g_skrMode);

    cmd.AddValue("skrDistanceModel",
             "Distance-to-SKR model used when skrMode=0: 0=legacy-piecewise, 1=regression-calibrated",
             g_skrDistanceModel);

    cmd.AddValue("skrFloorBps",
                 "Optional debug SKR floor [bps]; use 0 for final physical runs",
                 g_skrFloorBps);

    cmd.AddValue("qMin", "QBuffer minimum bits", qMin);
    cmd.AddValue("qThr", "QBuffer threshold bits", qThr);
    cmd.AddValue("qCap", "QBuffer max threshold cap bits", qCap);
    cmd.AddValue("sMin", "SBuffer minimum bits", sMin);
    cmd.AddValue("sThr", "SBuffer threshold bits", sThr);
    cmd.AddValue("sCap", "SBuffer max threshold cap bits", sCap);
    cmd.AddValue("qbufMax", "QBuffer configured maximum bits", qbufMax);
    cmd.AddValue("rbufMax", "Relay SBuffer configured maximum bits", rbufMax);

    cmd.AddValue("relayBorrowBatchCapBits",
                 "A20 per-hop path borrowing cap in bits",
                 relayBorrowBatchCapBits);
    cmd.AddValue("relayBorrowTriggerBandBits",
             "A20 trigger band above QBuffer threshold in bits; 0 keeps the internal automatic 3*cap rule",
             relayBorrowTriggerBandBits);

    cmd.AddValue("appRateNear",
                 "Near-flow rate in bps for multi traffic mode",
                 appRateNear);

    cmd.AddValue("appRateMid",
                 "Mid-flow rate in bps for multi traffic mode",
                 appRateMid);

    cmd.AddValue("appRateFar",
                 "Far-flow rate in bps / single-flow rate",
                 appRateFar);

    cmd.AddValue("relayPrioNear",
                 "Near-flow priority",
                 relayPrioNear);

    cmd.AddValue("relayPrioMid",
                 "Mid-flow priority",
                 relayPrioMid);

    cmd.AddValue("relayPrioFar",
                 "Far-flow priority",
                 relayPrioFar);

    cmd.AddValue ("simTime", "Simulation time (seconds)", simulationTime);
    cmd.AddValue ("appHoldTime", "How long (seconds) should QKDApp004 wait to close socket to KMS after receiving REST response?", appHoldTime);
    cmd.AddValue ("appStartTime", "Application start time (seconds)", appStartTime);
    cmd.AddValue ("appStopTime", "Application stop time (seconds)", appStopTime);
    cmd.AddValue ("qkdStartTime", "QKD start time (seconds)", qkdStartTime);
    cmd.AddValue ("qkdStopTime", "QKD stop time (seconds)", qkdStopTime);
    cmd.AddValue ("encryptionType", "Type of encryption to be used", encryptionType);
    cmd.AddValue ("authenticationType", "Type of authentication to be used", authenticationType);
    cmd.AddValue ("aesLifetime", "How many packets to encrypt with the same AES key?", aesLifetime);
    cmd.AddValue ("NumberOfKeyToFetchFromKMS",
                "Number of keys fetched from KMS per application request",
                numberOfKeyToFetchFromKMS);
    cmd.AddValue ("keyBufferLengthEncryption", "How many keys to store in local buffer of QKDApp004 for encryption?", keyBufferLengthEncryption);
    cmd.AddValue ("keyBufferLengthAuthentication", "How many keys to store in local buffer of QKDApp004 for authentication?", keyBufferLengthAuthentication);
    cmd.AddValue ("useCrypto", "Perform crypto functions?", useCrypto);
    cmd.AddValue ("seed", "Random seed value", seed);
    cmd.AddValue ("trace", "Enable datapath stats and pcap traces", trace);

    ////add
    cmd.AddValue ("rngRun", "Random run number (ns-3 RngSeedManager::SetRun)", rngRun);
    cmd.Parse (argc, argv);

    appRate = appRateFar;

    ApplyScenarioDefaults(scenario,
                      qMin, qThr, qCap,
                      sMin, sThr, sCap,
                      relayBorrowBatchCapBits,
                      relayBorrowTriggerBandBits);

    std::cout << "[SECOQC-LEO-CMD] scenario=" << scenario
            << " trafficMode=" << trafficMode
            << " enableGsLeoSkr=" << (enableGsLeoSkr ? 1 : 0)
            << " relayBorrowBatchCapBits=" << relayBorrowBatchCapBits
            << " relayBorrowTriggerBandBits=" << relayBorrowTriggerBandBits
            << " NumberOfKeyToFetchFromKMS=" << numberOfKeyToFetchFromKMS
            << " qThr=" << qThr
              << " qCap=" << qCap
              << " sThr=" << sThr
              << " sCap=" << sCap
              << " qbufMax=" << qbufMax
              << " rbufMax=" << rbufMax
              << " skrMode=" << g_skrMode
                << " skrDistanceModel=" << g_skrDistanceModel
                << " skrDt=" << g_SkrDt
              << " eminDeg=" << g_EminDeg
              << " smaxKbps=" << g_SmaxKbps
              << " seed=" << seed
              << " rngRun=" << rngRun
              << std::endl;

    ///////6.1.26////////////////////////////////
    // --- otevři output CSV pro buffery ---
    std::ostringstream prefix;
    prefix << "buf_traces"
        << "_sc-" << scenario
        << "_enc-" << encryptionType
        << "_auth-" << authenticationType
        << "_tm-" << trafficMode
        << "_near-" << appRateNear
        << "_mid-" << appRateMid
        << "_far-" << appRateFar
        << "_seed-" << seed
        << "_run-" << rngRun;

    OpenBufferTraceFiles(prefix.str());

    std::ostringstream sprefix;
    sprefix << "sbuf_traces"
        << "_sc-" << scenario
        << "_enc-" << encryptionType
        << "_auth-" << authenticationType
        << "_tm-" << trafficMode
        << "_near-" << appRateNear
        << "_mid-" << appRateMid
        << "_far-" << appRateFar
        << "_seed-" << seed
        << "_run-" << rngRun;
    OpenSBufferTraceFiles(sprefix.str());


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

    ///////////////////LEO
    // ---- Mobility: static for most nodes, Waypoint for selected "LEO" relays ----
    const double Rz = 6371000.0;   // Earth radius [m]
    const double h  = 500000.0;    // LEO altitude [m]
    const double R  = Rz + h;      // orbit radius [m]
    const double period = 5400.0;  // [s] ~90 min
    const double sim_time = static_cast<double>(simulationTime);
    const int    n_wp = static_cast<int>(sim_time) + 1; // 1 Hz waypoints

    auto InstallStatic = [&](uint32_t nodeId, const Vector& pos){
        Ptr<ConstantPositionMobilityModel> m = CreateObject<ConstantPositionMobilityModel>();
        m->SetPosition(pos);
        n.Get(nodeId)->AggregateObject(m);
    };

    auto InstallLeoWaypoint = [&](uint32_t nodeId, double theta0){
        Ptr<WaypointMobilityModel> m = CreateObject<WaypointMobilityModel>();
        n.Get(nodeId)->AggregateObject(m);
        for (int i=0; i<n_wp; ++i){
            double t = i * (sim_time / (n_wp - 1));
            double angle = theta0 + 2.0 * M_PI * t / period;
            m->AddWaypoint(Waypoint(Seconds(t), Vector(R*std::cos(angle), R*std::sin(angle), 0.0)));
        }
    };

    // GS nodes (Earth surface)
    InstallStatic(0,  Vector(Rz, 0.0, 0.0)); // n0 = GS (App source side)
    InstallStatic(10, Vector(Rz*std::cos(0.35), Rz*std::sin(0.35), 0.0)); // n10 = GS (App sink side)

    // LEO relays (moving)
    InstallLeoWaypoint(2, -0.291);
    InstallLeoWaypoint(8,  0.109);  // ≈ -0.011 

    // Remaining nodes: keep static on a small grid (not physically relevant, but avoids all-zero positions)
    for (uint32_t i=0; i<n.GetN(); ++i){
        if (i==0 || i==10 || i==2 || i==8) continue;
        InstallStatic(i, Vector(100.0*i, 0.0, 0.0));
    }
    ///////////////////////////////////////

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
        qThr,       //thr_bits
        qbufMax,  //max_bits
        512         //default key size in bits
    );
    QLinkHelper.ConfigureRSBuffers ( //Configure S-Buffers for relay (RBuffers)!
        {controlSiteA, controlSiteB, controlSiteC, controlSiteD, controlSiteE, controlSiteF},
        0,     //min_bits
        sThr, //thr_bits 16000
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

    /////////////////////////////////leo
    ApplicationContainer postprocessingApplications;

    ApplicationContainer pp_0_2 =
        QAHelper.InstallPostProcessing(
            n.Get(0),   //QKD module A
            n.Get(2),   //QKD module B
            InetSocketAddress (i0i2.GetAddress(0), 102),    //Address A
            InetSocketAddress (i0i2.GetAddress(1), 102),    //Address B
            n.Get(12),  //Controller-A
            n.Get(13),  //Controller-B
            ppKeySize,
            DataRate (ppKeyRate),
            ppPacketSize,
            DataRate (ppRate)
        );
    postprocessingApplications.Add(pp_0_2);
    ////////////////////////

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
    /////////////
    ApplicationContainer pp_8_10 =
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
    );
    postprocessingApplications.Add(pp_8_10);
    ///////////
    postprocessingApplications.Start (Seconds (qkdStartTime));
    postprocessingApplications.Stop (Seconds (qkdStopTime));

    ////////////////////////
    if (enableGsLeoSkr)
    {
        // 0–2: GS=n0, LEO=n2
        Ptr<QKDPostprocessingApplication> pp02A =
            DynamicCast<QKDPostprocessingApplication>(pp_0_2.Get(0));
        Ptr<QKDPostprocessingApplication> pp02B =
            DynamicCast<QKDPostprocessingApplication>(pp_0_2.Get(1));
        NS_ABORT_MSG_IF(pp02A == nullptr || pp02B == nullptr, "pp_0_2 is not QKDPostprocessingApplication");

        // 8–10: GS=n10, LEO=n8
        Ptr<QKDPostprocessingApplication> pp810A =
            DynamicCast<QKDPostprocessingApplication>(pp_8_10.Get(0));
        Ptr<QKDPostprocessingApplication> pp810B =
            DynamicCast<QKDPostprocessingApplication>(pp_8_10.Get(1));
        NS_ABORT_MSG_IF(pp810A == nullptr || pp810B == nullptr, "pp_8_10 is not QKDPostprocessingApplication");

        // start a hair after qkdStartTime
        Time t0 = Seconds(qkdStartTime) + MilliSeconds(1);

        Simulator::Schedule(t0, &StepKeyRateDynamicPP,
                            pp02A, pp02B, n.Get(0), n.Get(2), std::string("PP_0-2"));

        Simulator::Schedule(t0, &StepKeyRateDynamicPP,
                            pp810A, pp810B, n.Get(10), n.Get(8), std::string("PP_8-10"));
    }
    ////////////////////////


    //Set default values for applications created below
    Config::SetDefault ("ns3::QKDApp014::NumberOfKeyToFetchFromKMS", UintegerValue (numberOfKeyToFetchFromKMS));//Number of keys to obtain per request!
    Config::SetDefault ("ns3::QKDApp014::AuthenticationType", UintegerValue (authenticationType)); //(0-unauthenticated, 1-VMAC, 2-MD5, 3-SHA1)
    Config::SetDefault ("ns3::QKDApp014::EncryptionType", UintegerValue (encryptionType)); //(0-unencrypted, 1-OTP, 2-AES)
    Config::SetDefault ("ns3::QKDApp014::AESLifetime", UintegerValue (aesLifetime));
    Config::SetDefault ("ns3::QKDApp014::UseCrypto", UintegerValue (useCrypto));
  

    ApplicationContainer cryptographicApplications;
    std::vector<SecoqcLeoFlowConfig> flows;

    if (trafficMode == "single")
    {
        flows.push_back({
            "leo_far",
            0, 10,
            12, 17,
            11,
            appRateFar,
            relayPrioFar,
            8081
        });
    }
    else if (trafficMode == "multi")
    {
        // near: n0 -> n4, destination KM = n5
        flows.push_back({
            "leo_near",
            0, 4,
            12, 14,
            5,
            appRateNear,
            relayPrioNear,
            8081
        });

        // mid: n0 -> n8, destination KM = n9
        flows.push_back({
            "leo_mid",
            0, 8,
            12, 16,
            9,
            appRateMid,
            relayPrioMid,
            8082
        });

        // far: n0 -> n10, destination KM = n11
        flows.push_back({
            "leo_far",
            0, 10,
            12, 17,
            11,
            appRateFar,
            relayPrioFar,
            8083
        });
    }
    else
    {
        NS_FATAL_ERROR("Unknown trafficMode=" << trafficMode << ". Use single or multi.");
    }

    for (const auto& flow : flows)
    {
        Ipv4Address srcAddr;
        Ipv4Address dstAddr;

        if (flow.dstQkdNodeId == 4)
        {
            srcAddr = i0i2.GetAddress(0);
            dstAddr = i2i4.GetAddress(1);
        }
        else if (flow.dstQkdNodeId == 8)
        {
            srcAddr = i0i2.GetAddress(0);
            dstAddr = i6i8.GetAddress(1);
        }
        else if (flow.dstQkdNodeId == 10)
        {
            srcAddr = i0i2.GetAddress(0);
            dstAddr = i8i10.GetAddress(1);
        }
        else
        {
            NS_FATAL_ERROR("Unsupported dstQkdNodeId=" << flow.dstQkdNodeId);
        }

        std::cout << "[LEO-FLOW] label=" << flow.flowLabel
                  << " n" << flow.srcQkdNodeId
                  << " -> n" << flow.dstQkdNodeId
                  << " dstKmNodeId=" << flow.dstKmNodeId
                  << " rate=" << flow.rateBps
                  << " priority=" << flow.priority
                  << " port=" << flow.port
                  << std::endl;

        ApplicationContainer flowApps =
            QAHelper.InstallQKDApplication(
                n.Get(flow.srcQkdNodeId),
                n.Get(flow.dstQkdNodeId),
                InetSocketAddress(srcAddr, flow.port),
                InetSocketAddress(dstAddr, flow.port),
                n.Get(flow.srcCtlNodeId),
                n.Get(flow.dstCtlNodeId),
                "tcp",
                appPacketSize,
                DataRate(flow.rateBps),
                "etsi014"
            );

        RegisterFlowMetaForApps(flowApps,
                                flow.flowLabel,
                                flow.dstQkdNodeId,
                                flow.dstKmNodeId,
                                flow.rateBps,
                                flow.priority);

        cryptographicApplications.Add(flowApps);
    }

    cryptographicApplications.Start(Seconds(appStartTime));
    cryptographicApplications.Stop(Seconds(appStopTime));

    ApplySecoqcLeoFlowProfilesToAllKms(n, flows);

    if (scenario == "A20")
    {
        ConfigureSourceWinnerRecommendationOnAllKms(n, true, true, true);
        ConfigureSourceWinnerCoordinatorOnKmsNode(n, 1); // source KM node for QKD node n0
    }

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

    // SBuffer callbacks. This mirrors the chain runner and prevents unresolved callback symbols.
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/CurrentChange",
                    MakeCallback(&OnSCurrentCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/ThresholdChange",
                    MakeCallback(&OnSThresholdCtx));
    Config::Connect("/NodeList/*/ApplicationList/*/$ns3::QKDKeyManagerSystemApplication/BufferList/*/Mmax_printChange",
                    MakeCallback(&OnSCapCtx));
    ////////////////////////////////////////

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

    CollectRelayBorrowStatsFromAllKms(n);

    std::filesystem::create_directories("results_agg");

    std::ostringstream aggSuffix;
    aggSuffix << "sc-" << scenario
        << "_tm-" << trafficMode
        << "_enc-" << encryptionType
        << "_auth-" << authenticationType
        << "_cap-" << relayBorrowBatchCapBits
        << "_band-" << relayBorrowTriggerBandBits
        << "_fetch-" << numberOfKeyToFetchFromKMS
        << "_seed-" << seed
        << "_run-" << rngRun;

    QBuffer::DumpAggregatesCsv("results_agg/buffers_aggregate_summary_" + aggSuffix.str() + ".csv");
    QBuffer::DumpAggregatesCsv("buffers_aggregate_summary.csv");

    DumpBasicResultsAggCsv(scenario,
                       trafficMode,
                       seed,
                       rngRun,
                       encryptionType,
                       authenticationType,
                       static_cast<double>(appStartTime),
                       static_cast<double>(appStopTime),
                       relayBorrowBatchCapBits,
                       numberOfKeyToFetchFromKMS);


    //Finally print the graphs
    QLinkHelper.PrintGraphs();

    std::cout << "simTime:\t" << simulationTime << "\n";
    std::cout << "appStartTime:\t" << appStartTime << "\n";
    std::cout << "appStopTime:\t" << appStopTime << "\n";
    std::cout << "qkdStartTime:\t" << qkdStartTime << "\n";
    std::cout << "qkdStopTime:\t" << qkdStopTime << "\n";
    std::cout << "encryptionType:\t" << encryptionType << "\n";
    std::cout << "NumberOfKeyToFetchFromKMS:\t" << numberOfKeyToFetchFromKMS << "\n";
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
        << "_tm-" << trafficMode
        << "_near-" << appRateNear
        << "_mid-" << appRateMid
        << "_far-" << appRateFar
        << "_fetch-" << numberOfKeyToFetchFromKMS
        << "_seed-" << seed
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


/*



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
Sekce 5.1

chmod +x run_secoqc_static_A0_A20_validation_3seeds.sh
chmod +x summarize_A0_A20_validation_generic_v3.sh

time ./run_secoqc_static_A0_A20_validation_3seeds.sh 2>&1 | tee secoqc_static_validation_master.log

LATEST_DIR="$(ls -dt batch_secoqc_static_validation_* | head -1)"

./summarize_A0_A20_validation_generic_v3.sh "$LATEST_DIR" 2>&1 | tee secoqc_static_validation_summary.log

ls -lah "$LATEST_DIR/_summary"

zip -9 -r secoqc_static_validation_results_with_summary.zip \
  "$LATEST_DIR/_summary" \
  secoqc_static_validation_master.log \
  secoqc_static_validation_summary.log







time ./run_secoqc_static_A0_A20_validation_3seeds.sh 2>&1 | tee secoqc_static_1seed_master.log

./summarize_A0_A20_validation_generic_v3.sh "$LATEST_DIR" 2>&1 | tee secoqc_static_1seed_summary.log

LATEST_DIR="batch_secoqc_static_validation_20260504_153220"

./summarize_A0_A20_validation_generic_v3.sh "$LATEST_DIR" 2>&1 | tee secoqc_static_1seed_summary.log

///////////////////////////////////cap sweep/////////////
./run_secoqc_static_A0_A20_validation_capsweep_v1.sh 2>&1 | tee secoqc_static_capsweep_run.log

LATEST_DIR="batch_secoqc_static_capsweep_20260504_175506"

LATEST_DIR=$(ls -dt batch_secoqc_static_capsweep_* | head -1)

./summarize_A0_A20_validation_generic_v4_capsafe.sh "$LATEST_DIR" 2>&1 | tee secoqc_static_capsweep_summary.log

------------------------------------

CAP_VALUES="5120 7680 10240" TRIGGER_BAND_BITS=30720 \
./run_secoqc_static_A0_A20_validation_capsweep_v1.sh \
2>&1 | tee secoqc_static_capsweep_fixed_trigger_run.log

*/


/*
KEY_FETCH_VALUES="3 5 8" CAP_BITS=10240 TRIGGER_BAND_BITS=30720 ENCRYPTION_TYPE=1 \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v2.sh \
2>&1 | tee secoqc_static_keyfetchsweep_run.log

LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_* | head -1)

./summarize_A0_A20_validation_generic_v5_keyfetchsafe.sh "$LATEST_DIR" \
2>&1 | tee secoqc_static_keyfetchsweep_summary.log
*/

/*
diff. fetch - 2,3,4,5,6
10 runs - 500

./run_secoqc_static_A0_A20_validation_keyfetchsweep_v6_fetch2_6_10runs.sh \
2>&1 | tee secoqc_static_keyfetchsweep_fetch2_6_10runs.log

LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_* | head -1)

./summarize_A0_A20_validation_generic_v6_keyfetchsafe.sh "$LATEST_DIR" \
2>&1 | tee secoqc_static_keyfetchsweep_fetch2_6_10runs_summary.log

///30 runs - 1500
N_RUNS=30 ./run_secoqc_static_A0_A20_validation_keyfetchsweep_v6_fetch2_6_10runs.sh \
2>&1 | tee secoqc_static_keyfetchsweep_fetch2_6_30runs.log

*/

/*

N_RUNS=1 KEY_FETCH_VALUES="2 3 5" \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v7_fetch2_3_5.sh



N_RUNS=10 KEY_FETCH_VALUES="2 3 5" \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v7_fetch2_3_5.sh


LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe.sh "$LATEST_DIR"
*/


//// --enableGsLeoSkr=1 --skrMode=0 --skrDistanceModel=1


/*

stdbuf -oL -eL ./ns3 run "examples_secoqc_leo_qos_multiapp \
--scenario=A20 \
--trafficMode=multi \
--enableGsLeoSkr=1 \
--skrMode=0 \
--eminDeg=12 \
--smaxKbps=20 \
--skrDt=1 \
--skrFloorBps=0 \
--NumberOfKeyToFetchFromKMS=5 \
--relayBorrowBatchCapBits=10240 \
--relayBorrowTriggerBandBits=30720 \
--simTime=500 \
--qkdStartTime=0 \
--qkdStopTime=500 \
--appStartTime=100 \
--appStopTime=440 \
--encryptionType=1 \
--qThr=100352 \
--appRateNear=2000 \
--appRateMid=5000 \
--appRateFar=8000 \
--seed=101 \
--rngRun=1" 2>&1 | tee hybrid_A20_AES_syncleo_shifted_T500_seed101_run1.log

*/


/*
LEO-GS hybrid tests:
1 scenar


N_RUNS=1 KEY_FETCH_VALUES="2 3 5" \
time ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v1_fetch2_3_5.sh \
2>&1 | tee hybrid_keyfetch_2_3_5_1run_master.log


N_RUNS=10 KEY_FETCH_VALUES="2 3 5" \
time ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v1_fetch2_3_5.sh \
2>&1 | tee hybrid_keyfetch_2_3_5_10runs_master.log

-----------------------
LATEST_DIR=$(ls -dt batch_secoqc_hybrid_keyfetchsweep_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe_hybrid_v1.sh "$LATEST_DIR" \
2>&1 | tee hybrid_keyfetch_2_3_5_1run_summary.log

-------------------------------------------------------
LEO-GS hybrid tests:
5 scenaru

export N_RUNS=10
export KEY_FETCH_VALUES="2 3 5"

/usr/bin/time -v ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v2_5cases_fetch2_3_5.sh \
2>&1 | tee hybrid_5cases_keyfetch_2_3_5_10runs_master.log

LATEST_DIR=$(ls -dt batch_secoqc_hybrid_keyfetchsweep_5cases_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe_hybrid_v1.sh "$LATEST_DIR" \
2>&1 | tee hybrid_5cases_keyfetch_2_3_5_10runs_summary.log

*/


/*
STATIC 50 runs


--------------------
N_RUNS=50 KEY_FETCH_VALUES="2 3 5" \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v9_fetch2_3_5_50runs_minimal.sh



LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe.sh "$LATEST_DIR"


__________________________s citaci>

RUN_LABEL=50run_fetch2_3_5_minimal_tags \
N_RUNS=50 KEY_FETCH_VALUES="2 3 5" \
./run_secoqc_static_A0_A20_validation_keyfetchsweep_v10_fetch2_3_5_50runs_minimal_tags.sh


LATEST_DIR=$(ls -dt batch_secoqc_static_keyfetchsweep_50run_fetch2_3_5_minimal_tags_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe.sh "$LATEST_DIR"

*/


/*
HYBRID 50 runs


N_RUNS=50 \
KEY_FETCH_VALUES="2 3 5" \
RUN_LABEL=50run_fetch2_3_5 \
KEEP_FULL_LOGS=0 \
KEEP_ONLY_LOGS=0 \
A20_MINIMAL_EVENT_LOGS=1 \
COPY_SKR_CSV=0 \
/usr/bin/time -v ./run_secoqc_hybrid_A0_A20_validation_keyfetchsweep_v3_5cases_fetch2_3_5_50runs_progress_ultralight.sh \
2>&1 | tee hybrid_5cases_keyfetch_2_3_5_50runs_master_ultralight.log


-------------------------

LATEST_DIR=$(ls -dt batch_secoqc_hybrid_keyfetchsweep_5cases_50run_fetch2_3_5_* | head -1)

./summarize_A0_A20_validation_generic_v7_keyfetchsafe_hybrid_v1.sh "$LATEST_DIR" \
2>&1 | tee hybrid_5cases_keyfetch_2_3_5_50runs_summary.log

*/