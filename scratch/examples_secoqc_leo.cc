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
SentPacket(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataAppSent.find(appId);
    if(it == m_dataAppSent.end())
        m_dataAppSent.insert(std::make_pair(appId, std::make_pair(1, p->GetSize() )) );
    else{
        it->second.first++;
        it->second.second += p->GetSize();
    }
}

void MissedSendPacketCall (std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_missedSendPacketCalls.find(appId);
    if(it == m_missedSendPacketCalls.end())
        m_missedSendPacketCalls.insert(std::make_pair(appId, 1));
    else
        it->second++;
}

void
ReceivedPacket(std::string context, const std::string& appId, Ptr<const Packet> p){

    auto it = m_dataAppReveived.find(appId);
    if(it == m_dataAppReveived.end())
        m_dataAppReveived.insert(std::make_pair(appId, std::make_pair(1, p->GetSize())) );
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



//////////////////////////////////6.1.26//////////////////////////////////////
//#include <cctype>   // přidej k includes nahoře (kvůli std::isdigit)

// ---- Buffer trace CSV outputs ----
static std::ofstream g_bufMq;
static std::ofstream g_bufThr;
static std::ofstream g_bufCap;
static std::ofstream g_bufKai;
static std::ofstream g_bufEwma;
static std::ofstream g_bufServe;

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
}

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
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(3));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(2048));

        Config::SetDefault("ns3::QBuffer::KaiLow", DoubleValue(0.30));
        Config::SetDefault("ns3::QBuffer::KaiHigh", DoubleValue(0.85));  ///
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(1)); //

        Config::SetDefault("ns3::SBuffer::EnableSAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::SBuffer::SBufferEnforceThreshold",  BooleanValue(false)); // typicky u tebe
    }
    else if (scenario == "A2") {
        // KAI + EWMA (vyhlazenější, stabilnější)
        Config::SetDefault("ns3::QBuffer::EnableAdaptiveThreshold", BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableKai",              BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EnableEwma",             BooleanValue(true));
        Config::SetDefault("ns3::QBuffer::EwmaAlpha",              DoubleValue(0.50));

        // aby byl rozdíl vidět: A2 konzervativnější
        Config::SetDefault("ns3::QBuffer::AdaptTrendCountForAction", UintegerValue(3));
        Config::SetDefault("ns3::QBuffer::AdaptStepBits",            UintegerValue(8192));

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
    uint32_t numberOfKeyToFetchFromKMS = 4;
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
    uint32_t ppKeySize = 8192; //In bytes
    uint32_t ppPacketSize = 320; //In bytes 100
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
    ///A3=no-threshold (thr=min, no block)"

    std::string scenario = "A2"; // A0, A1, A2, A3    /////////////Works - A2
    cmd.AddValue("scenario",
                "Scenario: A0=static+block, A1=KAI(no EWMA), A2=KAI+EWMA, A3=no-threshold (thr=min, no block)",
                scenario);

    // QBuffer parametry (použij svoje proměnné z mainu)
    uint32_t qMin = 1024;              // nebo co používáš jako qbufMinBits
    uint32_t qThr = 100000;         // typicky default threshold 100000  200000
    uint32_t qCap = 150000;         // MaxThresholdCap (oranžová) 150000  250000

    // SBuffer parametry (použij svoje proměnné)
    uint32_t sMin = 0;              // nebo SMinimal
    uint32_t sThr = 32000;          // typicky start threshold 32000
    uint32_t sCap = 40000;          // SMaxThresholdCap (oranžová) 42000 // 40000

    // ---------------- Scenario defaults (MUST be before buffers are created) ----------------

    uint32_t qbufMax = 250000; //1000000
    uint32_t rbufMax = 256000; //256000

    ApplyScenarioDefaults(scenario, qMin, qThr, qCap, sMin, sThr, sCap);
    std::cout << "[SCENARIO] " << scenario
            << " qMin=" << qMin << " qThr=" << qThr << " qCap=" << qCap
            << " sMin=" << sMin << " sThr=" << sThr << " sCap=" << sCap
            << std::endl;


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
    //bool enableGsLeoSkr = true;
    //cmd.AddValue("enableGsLeoSkr", "Enable time-varying GS–LEO SKR on PP links (0–2 and 8–10)", enableGsLeoSkr);
    //cmd.AddValue("skrDt", "GS–LEO SKR update period [s]", g_SkrDt);
    //cmd.AddValue("eminDeg", "Elevation mask [deg]", g_EminDeg); 
    //cmd.AddValue("smaxKbps", "SKR saturation [kbps]", g_SmaxKbps);
    bool enableGsLeoSkr = true;
    g_SkrDt = 1.0;
    g_EminDeg = 12.0; //12.0
    g_SmaxKbps = 20.0;
    //////////


    ////add
    cmd.AddValue ("rngRun", "Random run number (ns-3 RngSeedManager::SetRun)", rngRun);
    cmd.Parse (argc, argv);

    ///////6.1.26////////////////////////////////
    // --- otevři output CSV pro buffery ---
    std::ostringstream prefix;
    prefix << "buf_traces"
        << "_sc-" << scenario
        << "_enc-" << encryptionType
        << "_auth-" << authenticationType
        << "_rate-" << appRate
        << "_seed-" << seed
        << "_run-" << rngRun;

    OpenBufferTraceFiles(prefix.str());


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
    InstallLeoWaypoint(8,  0.059 - 0.0698);  // ≈ -0.011  (overhead o ~60 s později)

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

    QBuffer::DumpAggregatesCsv("buffers_aggregate_summary.csv");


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
    << "_rate-" << appRate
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
    /////////////////////////////////


    Ratio();
    Simulator::Destroy ();
}
