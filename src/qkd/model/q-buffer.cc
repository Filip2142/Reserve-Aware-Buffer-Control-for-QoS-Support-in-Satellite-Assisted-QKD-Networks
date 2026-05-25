/*
 * Copyright(c) 2022 DOTFEESA www.tk.etf.unsa.ba
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 *
 *
 * Authors: Miralem Mehic <miralem.mehic@ieee.org>
 *          Emir Dervisevic <emir.dervisevic@etf.unsa.ba>
 */


#include <algorithm>
#include <numeric>
#include <random>
#include "ns3/packet.h"
#include "ns3/simulator.h"
#include "ns3/log.h"
#include "ns3/boolean.h"
#include "ns3/double.h"
#include "ns3/uinteger.h"

#include "q-buffer.h"
#include "s-buffer.h"

#include <sstream>
#include <iomanip>
#include <fstream>
#include <cmath>

#include <unordered_set>

namespace ns3 {

    ////////////////////
    std::vector<ns3::QBuffer*> g_allBuffers;
    /////////////////

    NS_LOG_COMPONENT_DEFINE("QBuffer");

    NS_OBJECT_ENSURE_REGISTERED(QBuffer);

    TypeId
    QBuffer::GetTypeId()
    {
      static TypeId tid = TypeId("ns3::QBuffer")
        .SetParent<Object>()
        .AddConstructor<QBuffer>()
        .AddAttribute("Minimal",
                       "The minimal amount of key material in QKD storage(bits)",
                       UintegerValue(1000000), //1Mb
                       MakeUintegerAccessor(&QBuffer::m_minKeyBit),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("Maximal",
                       "The maximal amount of key material in QKD storage(bits)",
                       UintegerValue(1000000000), //1Gb
                       MakeUintegerAccessor(&QBuffer::m_maxKeyBit),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("Threshold",
                       "The threshold amount of key material in QKD(bits)",
                       UintegerValue(200000), //2Mb
                       MakeUintegerAccessor(&QBuffer::m_thresholdKeyBit),
                       MakeUintegerChecker<uint32_t>())

        .AddAttribute("CalculationTimePeriod",
                       "The period of time(in seconds) to calculate average amount of the key in the buffer",
                       UintegerValue(5), // in seconds
                       MakeUintegerAccessor(&QBuffer::m_recalculateTimePeriod),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("MaxNumberOfRecordedKeyCharingTimePeriods",
                       "The maximal number of values which are stored for calculation of average key charging time period",
                       UintegerValue(5),
                       MakeUintegerAccessor(&QBuffer::m_maxNumberOfRecordedKeyChargingTimePeriods),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("DefaultKeySize",
                       "The default key size",
                       UintegerValue(512),
                       MakeUintegerAccessor(&QBuffer::m_defaultKeySize),
                       MakeUintegerChecker<uint32_t>())

        .AddTraceSource("ThresholdChange",
                         "The change trace for threshold amount of key material in QKD storage",
                         MakeTraceSourceAccessor(&QBuffer::m_thresholdKeyBitChangeTrace),
                         "ns3::QBuffer::ThresholdChange")

        .AddTraceSource("CurrentChange",
                        "The change trace for current amount of key material in QKD storage",
                         MakeTraceSourceAccessor(&QBuffer::m_currentKeyBitChangeTrace),
                         "ns3::QBuffer::CurrentChange")

        .AddTraceSource("CurrentIncrease",
                        "The increase trace for current amount of key material in QKD storage - TOTAL GRAPH",
                         MakeTraceSourceAccessor(&QBuffer::m_currentKeyBitIncreaseTrace),
                         "ns3::QBuffer::CurrentIncrease")
        .AddTraceSource("CurrentDecrease",
                        "The decrease trace for current amount of key material in QKD storage - TOTAL GRAPH",
                         MakeTraceSourceAccessor(&QBuffer::m_currentKeyBitDecreaseTrace),
                         "ns3::QBuffer::CurrentDecrease")

        .AddTraceSource("StatusChange",
                        "The change trace for current status of QKD storage",
                         MakeTraceSourceAccessor(&QBuffer::m_StatusChangeTrace),
                         "ns3::QBuffer::StatusChange")
        .AddTraceSource("CMetricChange",
                        "The change trace for current status of QKD storage",
                         MakeTraceSourceAccessor(&QBuffer::m_CMetricChangeTrace),
                         "ns3::QBuffer::CMetricChange")
        .AddTraceSource("AverageKeyChargingTimePeriod",
                        "The change trace for current status of QKD storage",
                         MakeTraceSourceAccessor(&QBuffer::m_averageKeyChargingTimePeriodTrace),
                         "ns3::QBuffer::AverageKeyChargingTimePeriod")

        .AddTraceSource("NewKeyAdded",
                        "The trace to monitor adding new key material to the buffer",
                         MakeTraceSourceAccessor(&QBuffer::m_newKeyAddedTrace),
                         "ns3::QBuffer::AverageKeyChargingTimePeriod")
        .AddTraceSource("KeyServed", //toDo: this should be monitored maybe on KMS! Due to transform functions!
                        "The threce to monitor key usage",
                         MakeTraceSourceAccessor(&QBuffer::m_keyServedTrace),
                         "ns3::QBuffer::AverageKeyChargingTimePeriod")
        ///////////////////////////////
        .AddTraceSource("Mmax_printChange",
                        "Max threshold (Mmax/grow-guard) value for plotting.",
                        MakeTraceSourceAccessor(&QBuffer::m_mmaxPrintChangeTrace),
                        "ns3::TracedValueCallback::Uint32")
        // --- Enforcement ---//  
        /*
        .AddAttribute("EnforceThreshold",
                        "If true, refuse serving keys that would drop below Mthr.",
                        BooleanValue(true),
                        MakeBooleanAccessor(&QBuffer::m_enforceThreshold),
                        MakeBooleanChecker())*/
            //////////////
        .AddAttribute("EnforceThreshold",
                "If true, refuse serving keys that would drop below Mthr.",
                BooleanValue(true),
                MakeBooleanAccessor(&QBuffer::m_enforceThreshold),
                MakeBooleanChecker())

        .AddAttribute("RelayFeedFrac",
                        "Fraction of [Mmin..Mthr] that must remain even for relay feeder fill.",
                        DoubleValue(0.50),
                        MakeDoubleAccessor(&QBuffer::m_relayFeedFrac),
                        MakeDoubleChecker<double>(0.0, 1.0))

        .AddAttribute("RelayAuthReserveBits",
                        "Hard reserve kept in QBuffer even during relay feeder fill.",
                        UintegerValue(4096),
                        MakeUintegerAccessor(&QBuffer::m_relayAuthReserveBits),
                        MakeUintegerChecker<uint32_t>())

        .AddAttribute("RelayHardFloorBits",
                "Absolute hard floor kept in QBuffer during RELAY_FEED serving. "
                "0 disables this extra hard-floor clamp.",
                UintegerValue(20000),
                MakeUintegerAccessor(&QBuffer::m_relayHardFloorBits),
                MakeUintegerChecker<uint32_t>())
            ///////////////////////////
        // --- KAI / EWMA / Adapt ---
        .AddAttribute("EnableKai",
                        "Emit KAI = normalized reserve (0..1).",
                        BooleanValue(true),
                        MakeBooleanAccessor(&QBuffer::m_enableKai),
                        MakeBooleanChecker())
        .AddAttribute("EnableEwma",
                        "Track EWMA(dM) trend.",
                        BooleanValue(true),
                        MakeBooleanAccessor(&QBuffer::m_enableEwma),
                        MakeBooleanChecker())
        .AddAttribute("EnableAdaptiveThreshold",
                        "Adapt Mthr using EWMA trend near guard zone.",
                        BooleanValue(true),
                        MakeBooleanAccessor(&QBuffer::m_enableAdaptiveThreshold),
                        MakeBooleanChecker())
        .AddAttribute("EwmaAlpha",
                        "EWMA alpha in [0,1].",
                        DoubleValue(0.45),  ///rychlost reakce na EWMA
                        MakeDoubleAccessor(&QBuffer::m_ewmaAlpha),
                        MakeDoubleChecker<double>(0.0,1.0))
        .AddAttribute("KaiPeriod",
                        "Period (s) for KAI/EWMA/Adapt updates.",
                        UintegerValue(1),
                        MakeUintegerAccessor(&QBuffer::m_kaiPeriod),
                        MakeUintegerChecker<uint32_t>(1))
        .AddAttribute("KaiLow",  "KAI low limit for raising threshold.",
                        DoubleValue(0.35),
                        MakeDoubleAccessor(&QBuffer::m_kaiLow),
                        MakeDoubleChecker<double>(0.0,1.0))
        .AddAttribute("KaiHigh", "KAI high limit for lowering threshold.",
                        DoubleValue(0.85),
                        MakeDoubleAccessor(&QBuffer::m_kaiHigh),
                        MakeDoubleChecker<double>(0.0,1.0))

        .AddAttribute("MaxThresholdCap",
                    "Upper cap for adaptive threshold (0 = use buffer physical max).",
                    UintegerValue(150000),                                                 // [ADDED]
                    MakeUintegerAccessor(&QBuffer::m_maxThresholdCap),               // [ADDED]
                    MakeUintegerChecker<uint32_t>())                                  // [ADDED]

        .AddAttribute("AdaptStepBits",
                    "Step (bits) to move the threshold up/down each decision tick.",
                    UintegerValue(4096),                                                 // [ADDED] 0 => spočítá se autotuningem
                    MakeUintegerAccessor(&QBuffer::m_adaptStepBits),                 // [ADDED]
                    MakeUintegerChecker<uint32_t>())                                  // [ADDED]

        .AddAttribute("GuardZoneBits",
                    "Guard band above threshold which triggers fast raise.",
                    UintegerValue(8192),           ///20 000                                      // [ADDED] 0 => spočítá se autotuningem
                    MakeUintegerAccessor(&QBuffer::m_guardZoneBits),                 // [ADDED]
                    MakeUintegerChecker<uint32_t>())                                  // [ADDED]

        .AddAttribute("AdaptTrendCountForAction",
                    "How many consecutive ticks in the same direction are needed to act.",
                    UintegerValue(2),                                                 // [ADDED] 0 => spočítá se autotuningem
                    MakeUintegerAccessor(&QBuffer::m_adaptTrendCountForAction),      // [ADDED]
                    MakeUintegerChecker<uint32_t>())                                  // [ADDED]

        .AddAttribute("AutoTuneAdapt",
                    "If true, compute AdaptStepBits/GuardZone/TrendCount from current buffer parameters.",
                    BooleanValue(false),                                               // [ADDED] NOT WORK
                    MakeBooleanAccessor(&QBuffer::m_autoTuneAdapt),                  // [ADDED]
                    MakeBooleanChecker())                                             // [ADDED]

        .AddAttribute ("AdaptStartTime",
                       "Simulation time (seconds) when KAI/EWMA/AdaptiveThreshold "//////////////////////
                       "and threshold enforcement start. 0 = from t=0.",
                       DoubleValue (0.0), //
                       MakeDoubleAccessor (&QBuffer::m_adaptStartTimeSec),
                       MakeDoubleChecker<double> (0.0))

        // --- Traces pro KAI/EWMA ---
        .AddTraceSource("KaiChange",
                        "Key Availability Indicator [0..1].",
                        MakeTraceSourceAccessor(&QBuffer::m_kaiChangeTrace),
                        "ns3::TracedValueCallback::Double")
        .AddTraceSource("EwmaDeltaChange",
                        "EWMA of buffer delta (bits/tick).",
                        MakeTraceSourceAccessor(&QBuffer::m_ewmaDeltaChangeTrace),
                        "ns3::TracedValueCallback::Double")
        .AddAttribute("EnableStats",
                        "Write per-buffer CSV metrics.",
                        BooleanValue(false),
                        MakeBooleanAccessor(&QBuffer::m_enableStats),
                        MakeBooleanChecker())   
        //////////////////////////6.1.26/////////////////
        .AddTraceSource("ServeDecision",
                    "Serve decision event: allowed/blocked with bits + level + thr.",
                    MakeTraceSourceAccessor(&QBuffer::m_serveDecisionTrace),
                    "ns3::TracedCallback<bool,uint32_t,uint32_t,uint32_t>")
        /////////////////////////////////////
        ;
      return tid;
    }

    QBuffer::QBuffer()
    {
        NS_LOG_FUNCTION(this);
        //////////////
        g_allBuffers.push_back(this);
    }

    void
    QBuffer::Configure(
        uint32_t Mmin,
        uint32_t Mthr,
        uint32_t Mmax,
        uint32_t Mcurr,
        uint32_t defaultKeySize
    )
    {
        NS_LOG_FUNCTION(this);
        m_minKeyBit = Mmin;
        m_thresholdKeyBit = Mthr;
        m_maxKeyBit = Mmax;
        m_currentKeyBit = Mcurr;
        m_defaultKeySize = defaultKeySize;
    }


    
     void
    QBuffer::Init(
        uint32_t dstKmNodeId,
        uint32_t Mmin,
        uint32_t Mthr,
        uint32_t Mmax,
        uint32_t Mcurrent,
        uint32_t defaultKeySize
    )
    {
        NS_LOG_FUNCTION(this
            << "\nDestination KM Node Id:" << dstKmNodeId
            << "\nMmin:" << Mmin << "\nMthr:" << Mthr
            << "\nMmax:" << Mmax << "\nMcurr:" << Mcurrent
            << "\nDefault key size:" << defaultKeySize
        );


        std::cout << "[QBuffer init] id=" << this 
        << " kai=" << m_enableKai
        << " ewma=" << m_enableEwma
        << " adapt=" << m_enableAdaptiveThreshold
        << " enforce=" << m_enforceThreshold
        << " thrBase=" << m_thresholdBase
        << " cap=" << m_maxThresholdCap 
        << "\nMmin:" << Mmin << "\nMthr:" << Mthr
            << "\nMmax:" << Mmax << "\nMcurr:" << Mcurrent
            << "\nDefault key size:" << defaultKeySize
        << '\n' << std::endl;

        NS_LOG_UNCOND("[QBUF:init]"
        << " node="   << (GetObject<Node>() ? GetObject<Node>()->GetId() : 0)
        << " idx="    << GetIndex()
        << " mthr="   << GetMthr()
        << " mmax="   << GetMmax()
        << " level="  << GetBitCount());

        std::cout << "[QBUF:init]"
        << " node="   << (GetObject<Node>() ? GetObject<Node>()->GetId() : 0)
        << " idx="    << GetIndex()
        << " mthr="   << GetMthr()
        << " mmax="   << GetMmax()
        << " level="  << GetBitCount()
        << '\n' << std::endl;


        ///////////testing
        std:: cout << "[QBUF:init] node=" << GetObject<Node>()   ////nepouzivat GetObject<Node>()->GetId()
        << " idx=" << GetIndex()
        << " thr=" << m_thresholdKeyBit
        << " cap=" << m_maxThresholdCap
        << " max=" << m_maxKeyBit
        << " adapt=" << m_enableAdaptiveThreshold
        << " kai=" << m_enableKai
        << " ewma=" << m_enableEwma
        << " alpha=" << m_ewmaAlpha
        << " step=" << m_adaptStepBits
        << " trendCnt=" << m_adaptTrendCountForAction
        << " guard=" << m_guardZoneBits;



        m_dstKmNodeId = dstKmNodeId;
        m_minKeyBit = Mmin;
        m_thresholdKeyBit = Mthr;
        m_maxKeyBit = Mmax;
        m_currentKeyBit = Mcurrent;
        m_defaultKeySize = defaultKeySize;

        m_bufferID = ++nBuffers;
        m_currentKeyBitPrevious = 0;
        m_noEntry = 0;
        m_period = 5;
        m_noAddNewValue = 0;
        m_lastKeyChargingTimeDuration = 0;

        m_bitsChargedInTimePeriod = 0;
        m_bitsUsedInTimePeriod = 0;
        m_c = 0;
        m_lastKeyChargingTimeStamp = 0;
        m_previousStatus = 0; 
        CheckState();

        /////////////inicializace statistik
        m_eval = PaperStats{};
        m_eval.tStartSec = m_eval.tLastSec = Simulator::Now().GetSeconds();
        //////////////

        /* //13.3.26
        // [ADDED] baseline & cap pro adaptaci
        m_thresholdBase   = m_thresholdKeyBit;                          
        ///////////////
        if (m_thresholdBase == 0) {
            m_thresholdBase = m_thresholdKeyBit;              
        }
        uint32_t cap = 150000; //(m_maxThresholdCap != 0) ? m_maxThresholdCap : m_maxKeyBit; 150000
        m_maxThresholdCap = cap;
        */

        m_thresholdBase = m_thresholdKeyBit;
        if (m_thresholdBase == 0)
        {
            m_thresholdBase = m_thresholdKeyBit;
        }

        // použij cap z atributu MaxThresholdCap;
        // když je 0, ber fyzické maximum bufferu
        const uint32_t cap =
            (m_maxThresholdCap != 0)
                ? std::min(m_maxThresholdCap, m_maxKeyBit)
                : m_maxKeyBit;

        m_maxThresholdCap = cap;

        // SPRÁVNĚ: vezmi cap, který už předal SBuffer; jinak použij fyzické maximum

        //1.12.
        
        /*const uint32_t cap = (m_maxThresholdCap != 0)
                        ? std::min(m_maxThresholdCap, m_maxKeyBit)
                        : m_maxKeyBit;*/
                        
        m_maxThresholdCap = cap;

        ////pridano 1.12
        //m_maxThresholdCap = Mmax;
        //const uint32_t cap = Mmax;
        //////////

        std::cout << "Mthr IS = " << m_thresholdKeyBit << std::endl;
        std::cout << "CAP IS = " << cap << std::endl;
        std::cout << "m_maxThresholdCap IS = " << cap << std::endl;

        // žlutá „Max Threshold“ = reálný cap (pro grafy)
        m_mmaxPrint = cap;
        std::cout << "m_mmaxPrint IS = " << cap << std::endl;
        //Simulator::ScheduleNow( &QBuffer::EmitMmaxTrace, this); // 1. bod v t=0

        // ořez Mthr do <min,max> s korektním pořadím mezí
        const uint32_t lo = std::min(m_thresholdBase, cap);
        const uint32_t hi = std::max(m_thresholdBase, cap);
        m_thresholdKeyBit = std::clamp<uint32_t>(m_thresholdKeyBit, lo, hi);
        //Simulator::ScheduleNow( &QBuffer::EmitThresholdTrace, this);

        m_initialTracesEmitted = false;

        //////////////////6.1.26///////////////////////
        // --- 1) baseline do grafů v t=0 ---
        if (!m_initialTracesEmitted)
        {
            // threshold + cap
            //EmitInitialTraces();

            Simulator::ScheduleNow(&QBuffer::EmitInitialTracesAtT0, this);


            // i Current (ať máš M_Q(t) hned od startu)
            m_currentKeyBitChangeTrace(m_currentKeyBit);

            // volitelné (když chceš mít křivky hned)
            m_kaiChangeTrace(m_kai);
            m_ewmaDeltaChangeTrace(m_emaBufferDelta);

            m_initialTracesEmitted = true;
        }

        //////////////////////////////////////////////

        ///zapnuti statistik
        // na úplném konci Init() (před případnými schedule/return)
        if (m_enableStats) 
        {
            EnableStats(true);
        }

        if (m_stateLogPeriod.GetSeconds() > 0.0)
            m_stateLogEv = Simulator::Schedule(Seconds(0.0), &QBuffer::PeriodicLog, this);

        ////////////////////
        // -> zajistí zápis STATSU i kdyby se destruktor nespustil
        Simulator::ScheduleDestroy
        (
            MakeEvent(&QBuffer::FlushStats, this, true)     // zapíše stats_nodeX_bufY_Q.csv a zavře
        );
        Simulator::ScheduleDestroy
        (
            MakeEvent(&QBuffer::DumpStatsCsv, this, std::string("summary")) // sepíše summary_nodeX_bufY_Q.csv
        );


        m_lastBufferLevel = m_currentKeyBit;
        m_emaBufferDelta = 0.0;
        m_kai = 1.0;
        m_adaptNegCount = m_adaptPosCount = 0;

        ////////////pridano 1. 12
        //m_enableKai = true;
        //m_enableEwma = true;
        //m_enableAdaptiveThreshold = true;
        ////

        if (m_enableKai || m_enableEwma || m_enableAdaptiveThreshold)
        {
            double now   = Simulator::Now ().GetSeconds ();
            double start = m_adaptStartTimeSec;

            double delay;
            if (now < start)
            {
                // první tik přesně v AdaptStartTime
                delay = start - now;
            }
            else
            {
                // init proběhl až po startu -> první tik za periodu
                delay = m_kaiPeriod;
            }

            m_adaptEvent = Simulator::Schedule (Seconds (delay),
                                                &QBuffer::AdaptiveUpdate,
                                                this);
        }


        if (m_enableStats) 
        {
            // první akumulace a hned řádek t=0
            StatsTick_AccumulateNow();
            AppendStatsRow();
        }


    }




        // --- na vhodné místo mezi ostatní metody QBuffer ---
    void QBuffer::AppendStatsRow()
    {
        if (!m_stats.enabled || !m_stats.csv.is_open()) return;

        // pomocné hodnoty do řádku
        const double t   = Simulator::Now().GetSeconds();
        const uint32_t cap = (m_maxThresholdCap != 0)
                        ? std::min(m_maxThresholdCap, m_maxKeyBit)
                        : m_maxKeyBit;
        const uint32_t state = GetState();  // 0 READY, 1 WARNING, 2 CHARGING, 3 EMPTY

        const uint32_t headroom = (m_currentKeyBit > m_thresholdKeyBit)
                        ? (m_currentKeyBit - m_thresholdKeyBit) : 0u;

        m_stats.csv << std::fixed << std::setprecision(2)
                    << t << ';'
                    << m_currentKeyBit << ';'
                    << m_thresholdKeyBit << ';'
                    << cap << ';'
                    << headroom << ';'      // <--- NOVÉ
                    << m_kai << ';'
                    << m_emaBufferDelta << ';'
                    << state << ';'
                    << (CanServe(m_defaultKeySize) ? 1 : 0) 
                    << '\n';

    }


    std::string
    QBuffer::StatsKindToken() const
    {
        return "Q";
    }

    std::string
    QBuffer::StatsFileStem() const
    {
        // lokální KMS id (tam, kde buffer běží)
        uint32_t localId = 0;
        if (Ptr<Node> n = GetObject<Node>()) {
            localId = n->GetId();
        }

        // peer = vzdálený KMS na druhém konci linky
        uint32_t peerId = m_dstKmNodeId;   // !!! pozor na název (Km, ne Kms)

        // GetIndex() nemáš const -> použijeme const_cast
        uint32_t idx = const_cast<QBuffer*>(this)->GetIndex();

        // Rozlišení Q vs. S podle dynamického typu
        const bool isS = (dynamic_cast<const SBuffer*>(this) != nullptr);

        std::ostringstream stem;
        stem << "node" << localId;
        // peer uváděj jen pokud dává smysl (QBuffer nebo známý peerId)
        if (!isS && peerId != 0) {
            stem << "_peer" << peerId;
        }
        stem << "_buf" << idx
            << "_" << (isS ? "S" : "Q");
        return stem.str();
    }



    void QBuffer::EnableStats(bool enable) 
    {
        m_stats.enabled = enable;
        if (!enable) return;

        if (!m_stats.csv.is_open()) 
        {
            const std::string stem = StatsFileStem();
            m_stats.csvName = "stats_" + stem + ".csv";   // souhrnný CSV
            m_stats.csv.open(m_stats.csvName, std::ios::out | std::ios::trunc);

            // hlavička
            // NOVÁ HLAVIČKA PRO TIMESERIES:
            //m_stats.csv << "tSec;levelBits;thrBits;capBits;kai;ema;state\n";
            //nova hlavicka
            //m_stats.csv << "tSec;levelBits;thrBits;capBits;headroomBits;kai;ema;state\n";

            m_stats.csv << "tSec;levelBits;thrBits;capBits;headroomBits;kai;ema;state;canServeDefault\n";

            m_stats.csv.flush();

            m_stats.tStart = m_stats.tLast = Simulator::Now().GetSeconds();
        }
    }

    ///////////6.1.2026////////////////
    void QBuffer::EnableStats(bool enable, double tickPeriodSec)
    {
        // 1) otevři CSV (pokud enable)
        EnableStats(enable);

        // 2) nastav periodu PeriodicLog (0 => vypnuto)
        if (tickPeriodSec <= 0.0)
        {
            m_stateLogPeriod = Seconds(0.0);
            if (m_stateLogEv.IsRunning())
            {
                m_stateLogEv.Cancel();
            }
            return;
        }

        m_stateLogPeriod = Seconds(tickPeriodSec);

        // 3) nastartuj PeriodicLog, pokud ještě neběží
        if (enable && m_stateLogPeriod.GetSeconds() > 0.0 && !m_stateLogEv.IsRunning())
        {
            m_stateLogEv = Simulator::Schedule(Seconds(0.0), &QBuffer::PeriodicLog, this);
        }
    }




    void QBuffer::FlushStats(bool last)
    {
        /*if (!m_stats.enabled || !m_stats.csv.is_open()) return;

        m_stats.tLast = Simulator::Now().GetSeconds();*/

        if (!m_stats.enabled || !m_stats.csv.is_open()) return;

        // DŮLEŽITÉ: dopočítej integrály až do aktuálního času
        StatsTick_AccumulateNow();

        // (volitelné, ale doporučuji) dokonči max epizodu M6, když končíme uprostřed outage
        if (last && m_stats.canServeDefaultPrevValid && !m_stats.canServeDefaultPrev
            && m_stats.serveOutageStartSec >= 0.0)
        {
            const double now = Simulator::Now().GetSeconds();
            const double dur = now - m_stats.serveOutageStartSec;
            m_stats.serveOutageTimeMax = std::max(m_stats.serveOutageTimeMax, dur);
        }

        /////////////
        const double thrAmpMean =
        (m_stats.thrUpdateCount ? (m_stats.thrAmplitudeAcc / double(m_stats.thrUpdateCount)) : 0.0);

        const double hrMean =
            (m_stats.headroomSamples ? (m_stats.headroomAcc / double(m_stats.headroomSamples)) : 0.0);

        double hrStd = 0.0;
        if (m_stats.headroomSamples) 
        {
            const double hrSqMean = m_stats.headroomSqAcc / double(m_stats.headroomSamples);
            const double var = std::max(0.0, hrSqMean - hrMean * hrMean);
            hrStd = std::sqrt(var);
        }
        ///////////////////

        m_stats.csv << std::fixed << std::setprecision(2)
                    << m_stats.tStart << ';'
                    << m_stats.tLast  << ';'
                    << m_stats.timeBelowThr << ';'
                    << m_stats.deficitAreaBitsSec << ';'
                    << m_stats.timeReady   << ';'
                    << m_stats.timeWarning << ';'
                    << m_stats.timeCharging<< ';'
                    << m_stats.timeEmpty   << ';'
                    << m_stats.bitsAdded   << ';'
                    << m_stats.bitsRemoved << ';'
                    << m_stats.thrRaiseCount << ';'
                    << m_stats.thrLowerCount << ';'
                    << m_stats.kaiSamples    << ';'
                    << m_stats.kaiMean       << ';'
                    << m_stats.kaiMax
                    << ';' << m_stats.outageCount
                    << ';' << m_stats.outageTimeTotal
                    << ';' << m_stats.outageTimeMax
                    << ';' << m_stats.recoverySamples
                    << ';' << m_stats.recoveryTimeAcc
                    << ';' << m_stats.recoveryTimeMax
                    << ';' << m_stats.thrUpdateCount
                    << ';' << thrAmpMean
                    << ';' << m_stats.headroomSamples
                    << ';' << hrMean
                    << ';' << hrStd
                    << '\n';

        if (last) 
        {
            m_stats.csv << "#SUMMARY\n"
                << "tStart;tLast;timeBelowThr;deficitAreaBitsSec;"
                << "timeReady;timeWarning;timeCharging;timeEmpty;"
                << "bitsAdded;bitsRemoved;thrRaiseCount;thrLowerCount;"
                << "kaiSamples;kaiMean;kaiMax"
                << ";outageCount;outageTimeTotal;outageTimeMax"
                << ";recoverySamples;recoveryTimeAcc;recoveryTimeMax"
                << ";thrUpdateCount;thrAmplitudeMean"
                << ";headroomSamples;headroomMean;headroomStd\n";

            //////////////////6.1////////
            // --- M6 final: pokud simulace končí uprostřed outage, zaktualizuj max epizodu ---
            if (m_stats.canServeDefaultPrevValid && !m_stats.canServeDefaultPrev && m_stats.serveOutageStartSec >= 0.0)
            {
                const double now = Simulator::Now().GetSeconds();
                const double dur = now - m_stats.serveOutageStartSec;
                m_stats.serveOutageTimeMax = std::max(m_stats.serveOutageTimeMax, dur);
            } 
            ///////////////////////////


            m_stats.csv << std::fixed << std::setprecision(2)
                        << m_stats.tStart << ';'
                        << m_stats.tLast  << ';'
                        << m_stats.timeBelowThr << ';'
                        << m_stats.deficitAreaBitsSec << ';'
                        << m_stats.timeReady   << ';'
                        << m_stats.timeWarning << ';'
                        << m_stats.timeCharging<< ';'
                        << m_stats.timeEmpty   << ';'
                        << m_stats.bitsAdded   << ';'
                        << m_stats.bitsRemoved << ';'
                        << m_stats.thrRaiseCount << ';'
                        << m_stats.thrLowerCount << ';'
                        << m_stats.kaiSamples    << ';'
                        << m_stats.kaiMean       << ';'
                        << m_stats.kaiMax       << ';'
                        // >>> doplněné nové sloupce:
                        << m_stats.outageCount      << ';'
                        << m_stats.outageTimeTotal  << ';'
                        << m_stats.outageTimeMax    << ';'
                        << m_stats.recoverySamples  << ';'
                        << m_stats.recoveryTimeAcc  << ';'
                        << m_stats.recoveryTimeMax  << ';'
                        << m_stats.thrUpdateCount   << ';'
                        << thrAmpMean               << ';'
                        << m_stats.headroomSamples  << ';'
                        << hrMean                   << ';'
                        << hrStd
                        << '\n';
        }
        if (last) m_stats.csv.close();
    }




    void QBuffer::AccumulateStateTime(double dtSec)
    {
        switch (GetState()) { // tvůj stavový getter
            case QBuffer::QSTATUS_READY:     m_eval.timeReadySec    += dtSec; break;
            case QBuffer::QSTATUS_WARNING:   m_eval.timeWarningSec  += dtSec; break;
            case QBuffer::QSTATUS_CHARGING:  m_eval.timeChargingSec += dtSec; break;
            case QBuffer::QSTATUS_EMPTY:     m_eval.timeEmptySec    += dtSec; break;
            default: break;
        }
    }


    void QBuffer::AccountKaiSample(double kai)
    {
        // původní m_eval
        m_eval.kaiSamples++;
        m_eval.kaiMean += (kai - m_eval.kaiMean) / double(m_eval.kaiSamples);
        if (kai > m_eval.kaiMax) m_eval.kaiMax = kai;

        // totéž i do m_stats  ➜ aby summary z m_stats mělo KAI
        m_stats.kaiSamples++;
        m_stats.kaiMean += (kai - m_stats.kaiMean) / double(m_stats.kaiSamples);
        if (kai > m_stats.kaiMax) m_stats.kaiMax = kai;
    }

    void QBuffer::DumpStatsCsv(const std::string& prefix)
    {
        std::ostringstream fn;
        fn << (prefix.empty()? "stats" : prefix)
            << "_node" << m_dstKmNodeId
            << "_buf"  << m_bufferID
            << ((dynamic_cast<SBuffer*>(this))? "_S" : "_Q")
            << ".csv";


        ///////////////////////
        const double thrAmpMean =
        (m_stats.thrUpdateCount ? (m_stats.thrAmplitudeAcc / double(m_stats.thrUpdateCount)) : 0.0);

        const double hrMean =
            (m_stats.headroomSamples ? (m_stats.headroomAcc / double(m_stats.headroomSamples)) : 0.0);

        double hrStd = 0.0;
        if (m_stats.headroomSamples) {
            const double hrSqMean = m_stats.headroomSqAcc / double(m_stats.headroomSamples);
            const double var = std::max(0.0, hrSqMean - hrMean * hrMean);
            hrStd = std::sqrt(var);
        }
        ///////////

        std::ofstream f(fn.str(), std::ios::out);
        f << "tStart;tLast;"
            << "timeBelowThr;deficitAreaBitsSec;"
            << "timeReady;timeWarning;timeCharging;timeEmpty;"
            << "bitsAdded;bitsRemoved;"
            << "thrRaiseCount;thrLowerCount;"
            << "kaiSamples;kaiMean;kaiMax"
            // + za kaiMax doplň:
                        << ";outageCount;outageTimeTotal;outageTimeMax"
                        << ";recoverySamples;recoveryTimeAcc;recoveryTimeMax"
                        << ";thrUpdateCount;thrAmplitudeMean"
                        << ";headroomSamples;headroomMean;headroomStd"
                        << ";serveOutageCount;serveOutageTimeTotal;serveOutageTimeMax\n";

                        ;

        f << std::fixed << std::setprecision(2)
            << m_stats.tStart << ";" << m_stats.tLast << ";"
            << m_stats.timeBelowThr << ";" << m_stats.deficitAreaBitsSec << ";"
            << m_stats.timeReady << ";" << m_stats.timeWarning << ";"
            << m_stats.timeCharging << ";" << m_stats.timeEmpty << ";"
            << m_stats.bitsAdded << ";" << m_stats.bitsRemoved << ";"
            << m_stats.thrRaiseCount << ";" << m_stats.thrLowerCount << ";"
            << m_stats.kaiSamples << ";" << m_stats.kaiMean << ";" << m_stats.kaiMax

            << ';' << m_stats.outageCount
            << ';' << m_stats.outageTimeTotal
            << ';' << m_stats.outageTimeMax
            << ';' << m_stats.recoverySamples
            << ';' << m_stats.recoveryTimeAcc
            << ';' << m_stats.recoveryTimeMax
            << ';' << m_stats.thrUpdateCount
            << ';' << thrAmpMean
            << ';' << m_stats.headroomSamples
            << ';' << hrMean
            << ';' << hrStd

            << ';' << m_stats.serveOutageCount
            << ';' << m_stats.serveOutageTimeTotal
            << ';' << m_stats.serveOutageTimeMax


            << "\n";
    }

    //////////////
    void
    QBuffer::DumpAggregatesCsv(const std::string& fileName)
    {
        std::ofstream f(fileName.c_str(), std::ios::out | std::ios::trunc);
        if (!f)
        {
            std::cerr << "Cannot open aggregate CSV: " << fileName << "\n";
            return;
        }

        // Header
        /*f << "bufType;nBuffers;simT;"
        << "sumTimeBelowThr;meanTimeBelowThr;"
        << "sumDeficitArea;meanDeficitArea;"
        << "sumBitsAdded;sumBitsRemoved;"
        << "sumOutageCount;sumOutageTimeTotal;maxOutageTime;"
        << "sumServeOutageCount;sumServeOutageTimeTotal;maxServeOutageTime;"
        << "kaiMeanWeighted;kaiMaxMax;"
        << "headroomMeanPooled;headroomStdPooled\n";*/

        f << "bufType;nBuffers;simT;"
        << "sumTimeBelowThr;meanTimeBelowThr;"
        << "sumDeficitArea;meanDeficitArea;"
        << "sumBitsAdded;sumBitsRemoved;"
        << "sumOutageCount;sumOutageTimeTotal;maxOutageTime;"
        << "sumServeOutageCount;sumServeOutageTimeTotal;maxServeOutageTime;"
        << "sumServeAllowedCount;sumServeRefusedCount;"
        << "sumServeAllowedBits;sumServeRefusedBits;"
        << "serveBlockedRatioCount;serveBlockedRatioBits;"
        << "kaiMeanWeighted;kaiMaxMax;"
        << "headroomMeanPooled;headroomStdPooled\n";

        auto dumpType = [&](char wantType)
        {
            uint64_t n = 0;

            double sumBelow = 0.0;
            double sumDef   = 0.0;

            uint64_t sumAdd = 0;
            uint64_t sumRem = 0;

            uint64_t sumOut = 0;
            double sumOutT  = 0.0;
            double maxOutT  = 0.0;

            // --- M6 aggregate (serve outage přes CanServe(DefaultKeySize)) ---
            uint64_t sumServeOut = 0;
            double   sumServeOutT = 0.0;
            double   maxServeOutT = 0.0;

            uint64_t sumServeAllowedCount = 0;
            uint64_t sumServeRefusedCount = 0;
            uint64_t sumServeAllowedBits  = 0;
            uint64_t sumServeRefusedBits  = 0;


            // KAI weighted mean
            uint64_t kaiN = 0;
            double kaiAcc = 0.0;
            double kaiMax = 0.0;

            // pooled headroom mean/std
            uint64_t hrN   = 0;
            double hrAcc   = 0.0;
            double hrSqAcc = 0.0;

            for (auto* b : g_allBuffers)
            {
                if (!b) continue;

                // Q vs S – u tebe už se to takto používá i v DumpStatsCsv
                const bool isS = (dynamic_cast<SBuffer*>(b) != nullptr);
                const char t = isS ? 'S' : 'Q';
                if (t != wantType) continue;

                if (!b->m_stats.enabled) continue;

                // dorovnej poslední interval do statistik
                b->StatsTick_AccumulateNow();

                n++;

                sumBelow += b->m_stats.timeBelowThr;
                sumDef   += b->m_stats.deficitAreaBitsSec;

                sumAdd   += b->m_stats.bitsAdded;
                sumRem   += b->m_stats.bitsRemoved;

                sumOut   += b->m_stats.outageCount;
                sumOutT  += b->m_stats.outageTimeTotal;
                maxOutT   = std::max(maxOutT, b->m_stats.outageTimeMax);

                sumServeOut  += b->m_stats.serveOutageCount;
                sumServeOutT += b->m_stats.serveOutageTimeTotal;
                maxServeOutT  = std::max(maxServeOutT, b->m_stats.serveOutageTimeMax);

                sumServeAllowedCount += b->m_stats.serveAllowedCount;
                sumServeRefusedCount += b->m_stats.serveRefusedCount;
                sumServeAllowedBits  += b->m_stats.serveAllowedBits;
                sumServeRefusedBits  += b->m_stats.serveRefusedBits;


                kaiN     += b->m_stats.kaiSamples;
                kaiAcc   += b->m_stats.kaiMean * double(b->m_stats.kaiSamples);
                kaiMax    = std::max(kaiMax, b->m_stats.kaiMax);

                hrN      += b->m_stats.headroomSamples;
                hrAcc    += b->m_stats.headroomAcc;
                hrSqAcc  += b->m_stats.headroomSqAcc;
            }

            const double simT = Simulator::Now().GetSeconds();
            const double meanBelow = (n ? sumBelow / double(n) : 0.0);
            const double meanDef   = (n ? sumDef   / double(n) : 0.0);

            const double kaiMeanW  = (kaiN ? kaiAcc / double(kaiN) : 0.0);

            const double hrMean = (hrN ? hrAcc / double(hrN) : 0.0);
            double hrStd = 0.0;
            if (hrN)
            {
                const double hrSqMean = hrSqAcc / double(hrN);
                hrStd = std::sqrt(std::max(0.0, hrSqMean - hrMean * hrMean));
            }

            const double serveBlockedRatioCount =
            ((sumServeAllowedCount + sumServeRefusedCount) > 0)
                ? static_cast<double>(sumServeRefusedCount) /
                static_cast<double>(sumServeAllowedCount + sumServeRefusedCount)
                : 0.0;

            const double serveBlockedRatioBits =
            ((sumServeAllowedBits + sumServeRefusedBits) > 0)
                ? static_cast<double>(sumServeRefusedBits) /
                static_cast<double>(sumServeAllowedBits + sumServeRefusedBits)
                : 0.0;

            /*f << wantType << ";" << n << ";" << simT << ";"
            << sumBelow << ";" << meanBelow << ";"
            << sumDef   << ";" << meanDef << ";"
            << sumAdd   << ";" << sumRem << ";"
            << sumOut   << ";" << sumOutT << ";" << maxOutT << ";"
            << sumServeOut << ";" << sumServeOutT << ";" << maxServeOutT << ";"
            << kaiMeanW << ";" << kaiMax << ";"
            << hrMean   << ";" << hrStd << "\n";*/

            f << wantType << ";" << n << ";" << simT << ";"
            << sumBelow << ";" << meanBelow << ";"
            << sumDef   << ";" << meanDef << ";"
            << sumAdd   << ";" << sumRem << ";"
            << sumOut   << ";" << sumOutT << ";" << maxOutT << ";"
            << sumServeOut << ";" << sumServeOutT << ";" << maxServeOutT << ";"
            << sumServeAllowedCount << ";" << sumServeRefusedCount << ";"
            << sumServeAllowedBits << ";" << sumServeRefusedBits << ";"
            << serveBlockedRatioCount << ";" << serveBlockedRatioBits << ";"
            << kaiMeanW << ";" << kaiMax << ";"
            << hrMean   << ";" << hrStd << "\n";

        };

        dumpType('Q');
        dumpType('S');
    }





    // Sečte čas od poslední události do teď a připíše ho do správného bucketu.
    // Současně dopočte "deficitní plochu" pod prahem (bits*seconds).
    void QBuffer::StatsTick_AccumulateNow()
    {
        if (!m_stats.enabled) return;

        const double now = Simulator::Now().GetSeconds();
        const double dt  = std::max(0.0, now - m_stats.tLast);
        m_stats.tLast = now;

        ///////////////6.1.
        // --- M6: outage přes CanServe(DefaultKeySize) ---
        // Stav pro interval [tLast_prev, now] odpovídá "prev" (stejně jako u integrací dt).
        const bool curServeable = CanServe(m_defaultKeySize);

        if (!m_stats.canServeDefaultPrevValid)
        {
            // inicializace
            m_stats.canServeDefaultPrev = curServeable;
            m_stats.canServeDefaultPrevValid = true;

            if (!curServeable)
            {
                m_stats.serveOutageCount = 1;
                m_stats.serveOutageStartSec = now; // začínáme v outage
            }
        }
        else
        {
            // integrace času podle předchozího stavu (platného během dt)
            if (!m_stats.canServeDefaultPrev)
            {
                m_stats.serveOutageTimeTotal += dt;
            }

            // detekce přechodů
            if (m_stats.canServeDefaultPrev && !curServeable)
            {
                // vstup do outage
                m_stats.serveOutageCount++;
                m_stats.serveOutageStartSec = now;
            }
            else if (!m_stats.canServeDefaultPrev && curServeable)
            {
                // výstup z outage – dopočti délku epizody a max
                if (m_stats.serveOutageStartSec >= 0.0)
                {
                    const double dur = now - m_stats.serveOutageStartSec;
                    m_stats.serveOutageTimeMax = std::max(m_stats.serveOutageTimeMax, dur);
                }
                m_stats.serveOutageStartSec = -1.0;
            }

            m_stats.canServeDefaultPrev = curServeable;
        }
        ////////////////////

        // 1) rozdělení času podle stavu (stav už v QBufferu máš – používáš
        //    stejné barvy v grafech: READY, WARNING, CHARGING, EMPTY)
        switch (GetState()) {
            case QBuffer::QSTATUS_READY:    m_stats.timeReady    += dt; break;
            case QBuffer::QSTATUS_WARNING:  m_stats.timeWarning  += dt; break;
            case QBuffer::QSTATUS_CHARGING: m_stats.timeCharging += dt; break;
            case QBuffer::QSTATUS_EMPTY:    m_stats.timeEmpty    += dt; break;
            default: break;
        }

        // 2) čas pod prahem a deficitní plocha (bits*sec)
        const uint32_t thr = m_thresholdKeyBit;      // tvoje proměnná
        const uint32_t lvl = m_currentKeyBit;        // tvoje proměnná
        if (lvl < thr) {
            m_stats.timeBelowThr += dt;
            m_stats.deficitAreaBitsSec += (double)(thr - lvl) * dt;
        }

        // --- M5: headroom statistika ---
        const double hr = (m_currentKeyBit > m_thresholdKeyBit)
                        ? double(m_currentKeyBit - m_thresholdKeyBit) : 0.0;
        m_stats.headroomAcc   += hr;
        m_stats.headroomSqAcc += hr * hr;
        m_stats.headroomSamples++;

    }



    void QBuffer::PeriodicLog()
    {
        StatsTick_AccumulateNow();


        ////////////////
        const double now = Simulator::Now().GetSeconds();
        const double dt  = std::max(0.0, now - m_eval.tLastSec);
        m_eval.tLastSec  = now;

        // 4.1 stavová doba
        AccumulateStateTime(dt);

        // 4.2 čas pod prahem + deficitní plocha
        if (m_currentKeyBit < m_thresholdKeyBit) {
        m_eval.timeBelowThrSec += dt;
        m_eval.deficitAreaBitsSec += double(m_thresholdKeyBit - m_currentKeyBit) * dt;
        }

        // 4.3 KAI vzorek (pokud má smysl)
        AccountKaiSample(m_kai);
        ////////////

        m_periodicLogFile = "buffers_logs.log";
        // 1) Lazy open souboru (jen jednou)
        if (!m_periodicLogStream.is_open()) 
        {

            if (m_periodicLogFile.empty()) 
            {
                m_periodicLogFile = "stats_" + StatsFileStem() + ".log";
            }


            m_periodicLogStream.open(m_periodicLogFile.c_str(),
                                    std::ios::out | std::ios::app);
            if (!m_periodicLogStream) 
            {
                std::cerr << "[QBuffer@" << this << "] cannot open "
                        << m_periodicLogFile << "\n";
            }
        }

        // 2) Sestav řádek
        uint32_t cap = (m_maxThresholdCap != 0) ? m_maxThresholdCap : m_maxKeyBit;

        /*std::ostringstream line;
        line << std::fixed << std::setprecision(2)
            << Simulator::Now().GetSeconds() << "s "
            << (dynamic_cast<SBuffer*>(this) ? "[SBuffer@" : "[QBuffer@")
            << this << "] "
            << "level=" << m_currentKeyBit
            << " thr="   << m_thresholdKeyBit
            << " cap="   << cap
            << " kai="   << m_kai
            << " ema="   << m_emaBufferDelta;

        // 3) Zápis do souboru + echo na stdout
        if (m_periodicLogStream.is_open()) 
        {
            //m_periodicLogStream << line.str() << '\n';
            m_periodicLogStream.flush();              // pro „hned to uvidím“; klidně můžeš vypnout kvůli výkonu
        }
        std::cout << line.str() << std::endl;*/

        // 4) Další běh
        m_stateLogEv = Simulator::Schedule(m_stateLogPeriod, &QBuffer::PeriodicLog, this);


                // už tam voláš StatsTick_AccumulateNow();
        // ...
        AppendStatsRow();

    }

    uint32_t QBuffer::nBuffers = 0;


    void QBuffer::EmitInitialTraces()
    {
        // aby se na grafech hned objevily baseline hodnoty
        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);  // modrá „Threshold“
        m_mmaxPrintChangeTrace(m_mmaxPrint);             // žlutá „Max Threshold“
        // pokud chceš, můžeš přidat i další jednorázové trasy (Mmin/Mmax/KAI/EWMA)
    }

    ///////////////6.1.26
    void
    QBuffer::EmitInitialTracesAtT0()
    {
        EmitInitialTraces();                    // thr + mmax_print
        m_currentKeyBitChangeTrace(m_currentKeyBit); // aby Mq mělo t=0
        m_kaiChangeTrace(m_kai);
        m_ewmaDeltaChangeTrace(m_emaBufferDelta);
    }
    ////////////////////////////////

    std::ofstream& QBufFile()
    {
        static std::ofstream f;
        static bool opened = false;
        if (!opened)
        {
            const char* p = std::getenv("QBUFFER_LOG_FILE");
            std::string path = p ? p : "qbuffer_debug.log";
            f.open(path.c_str(), std::ios::out | std::ios::app);
            opened = true;
        }
        return f;
    }

    // zapíše řádek do souboru (a volitelně i na stdout). Přidává timestamp simulátoru.
    inline void QBufWrite(const std::string& line, bool alsoStdout)
    {
        double t = ns3::Simulator::Now().GetSeconds();
        std::ofstream& f = QBufFile();
        f << std::fixed << std::setprecision(3) << t << "s " << line << '\n';
        f.flush();
        if (alsoStdout)
        {
            std::cout << std::fixed << std::setprecision(3) << t << "s " << line << '\n' << std::flush;
        }
    }

    uint32_t
    QBuffer::GetRelayHardFloorBitsAligned() const
    {
        const uint32_t ks = std::max<uint32_t>(m_defaultKeySize, 512u);

        if (m_relayHardFloorBits == 0 || ks == 0)
        {
            return m_relayHardFloorBits;
        }

        const uint32_t rem = m_relayHardFloorBits % ks;
        if (rem == 0)
        {
            return m_relayHardFloorBits;
        }

        return m_relayHardFloorBits + (ks - rem);
    }

    uint32_t
    QBuffer::GetRelayFeedFloorBits() const
    {
        const uint32_t ks = std::max<uint32_t>(m_defaultKeySize, 512u);

        auto AlignDown = [ks](uint32_t v) -> uint32_t
        {
            return (ks > 0) ? (v - (v % ks)) : v;
        };

        auto AlignUp = [ks](uint32_t v) -> uint32_t
        {
            if (ks == 0 || v == 0)
            {
                return v;
            }

            const uint32_t rem = v % ks;
            if (rem == 0)
            {
                return v;
            }

            return v + (ks - rem);
        };

        // Legacy local relay-feed reserve.
        const uint32_t authFloor =
            AlignUp(m_minKeyBit + m_relayAuthReserveBits);

        // Legacy fractional reserve inside [Mmin, Mthr].
        uint32_t fracFloor = m_minKeyBit;
        if (m_thresholdKeyBit > m_minKeyBit)
        {
            const double span = double(m_thresholdKeyBit - m_minKeyBit);
            fracFloor = m_minKeyBit +
                        static_cast<uint32_t>(std::round(m_relayFeedFrac * span));
        }
        fracFloor = AlignDown(fracFloor);

        // New absolute hard floor for A20-like RELAY_FEED serving.
        const uint32_t configuredHardFloor =
            (m_relayHardFloorBits > 0)
                ? AlignUp(m_relayHardFloorBits)
                : 0u;

        uint32_t floor = std::max(authFloor, fracFloor);
        floor = std::max(floor, configuredHardFloor);

        // RELAY_FEED floor must not exceed current threshold; otherwise no serving
        // below threshold would ever be possible. Threshold is aligned down for key quanta.
        const uint32_t thresholdAligned = AlignDown(m_thresholdKeyBit);

        if (floor > thresholdAligned)
        {
            floor = thresholdAligned;
        }

        return floor;
    }


    uint32_t
    QBuffer::GetRelayBorrowWindowBits() const
    {
        const uint32_t floor = GetRelayFeedFloorBits();

        if (m_thresholdKeyBit <= floor)
        {
            return 0u;
        }

        return m_thresholdKeyBit - floor;
    }

    bool
    QBuffer::CanServe (uint32_t bits, ServeReason reason) const
    {
        // Před startem politiky nebo bez enforcementu – čisté chování
        if (!m_enforceThreshold ||
            Simulator::Now ().GetSeconds () < m_adaptStartTimeSec)
        {
            return m_currentKeyBit >= bits;
        }

        uint32_t floorBits = m_thresholdKeyBit;

        // Relay feeder fill gets a softer gate than standard LOCAL fill.
        if (reason == ServeReason::RELAY_FEED)
        {
            floorBits = GetRelayFeedFloorBits();
        }

        if (m_currentKeyBit <= floorBits)
        {
            return false;
        }

        return (m_currentKeyBit - floorBits) >= bits;
    }

    bool
    QBuffer::CanServe (uint32_t bits) const
    {
        return CanServe(bits, ServeReason::LOCAL_FILL);
    }

    uint32_t
    QBuffer::GetServeableBits (ServeReason reason) const
    {
        if (!m_enforceThreshold ||
            Simulator::Now ().GetSeconds () < m_adaptStartTimeSec)
        {
            return m_currentKeyBit;
        }

        uint32_t floorBits = m_thresholdKeyBit;
        if (reason == ServeReason::RELAY_FEED)
        {
            floorBits = GetRelayFeedFloorBits();
        }

        return (m_currentKeyBit > floorBits)
                ? (m_currentKeyBit - floorBits)
                : 0u;
    }

    uint32_t
    QBuffer::GetServeableBits () const
    {
        return GetServeableBits(ServeReason::LOCAL_FILL);
    }



    ////pridano
    void QBuffer::EmitThresholdTrace()
    {
        std::cout << "THRESHOLD = " << m_thresholdKeyBit << std::endl;
        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
    }

    uint32_t
    QBuffer::GetMmaxPrint() const
    {
        return m_mmaxPrint;
    }

    void
    QBuffer::SetMmaxPrint(uint32_t v)
    {
        if (m_mmaxPrint == v) return;
        m_mmaxPrint = v;
        // Volitelně rovnou vyšleme změnu do trace (ať se to i vykreslí):
        m_mmaxPrintChangeTrace(m_mmaxPrint);
    }


    void QBuffer::EmitMmaxTrace() 
    {
        //casem udelat vypocet pro Mmax z Thresholdu??
        //uint32_t Mmax_print = 48000;
        m_mmaxPrintChangeTrace(m_mmaxPrint);   // pokud máš proměnnou Mmax_print
        std::cout << "[QBuffer] Mmax emit = " << m_mmaxPrint << std::endl;
    }
    //////

    QBuffer::~QBuffer()
    {
        /////pridano statistika

        // bezpečnost: zruš naplánované eventy a zavři log
        Simulator::Cancel(m_stateLogEv);
        Simulator::Cancel(m_adaptEvent);
        if (m_periodicLogStream.is_open()) m_periodicLogStream.close();

        StatsTick_AccumulateNow();
        FlushStats(true);
        DumpStatsCsv("summary");



        ////////////////////////
        NS_LOG_FUNCTION(this);
        m_keys.clear();
    }

    void
    QBuffer::Dispose()
    {
        NS_LOG_FUNCTION(this);
        Simulator::Cancel(m_calculateRoutingMetric);
    }

    uint32_t
    QBuffer::GetKeySize() const
    {
        return m_defaultKeySize;
    }

    bool compareByData(const QBuffer::data &a, const QBuffer::data &b)
    {
        return a.value > b.value;
    }

    void
    QBuffer::KeyCalculation()
    {
        NS_LOG_FUNCTION(this);
        m_currentKeyBitPrevious = m_currentKeyBit;

        struct QBuffer::data q;
        q.value = m_currentKeyBit;
        q.position = m_noEntry;

        while( m_previousValues.size() > m_period )
            m_previousValues.pop_back();

        m_previousValues.insert( m_previousValues.begin() ,q);

        //sort elements in descending order, first element has the maximum value
        std::sort(m_previousValues.begin(), m_previousValues.end(), compareByData);


        /*
        *   If maximal value is on the current location then it means that the current value is the highest in the period => function is rising
        *   Otherwise, function is going down
        */
        m_isRisingCurve =(m_previousValues[0].position == m_noEntry);
        CheckState();

        m_noEntry++;
    }

    void
    QBuffer::LogUpdate(uint32_t diffValue, bool positive)
    {
        NS_LOG_FUNCTION(this << m_currentKeyBit << diffValue << positive);

        ///////////////////////////////// TEMP TEMP TEMP /////////////////////////////////
        // Collect all keys in READY state
        /*
        NS_LOG_FUNCTION(this << "m_keys.size(): " << m_keys.size()); 
        uint32_t totalReadyKeyCount = 0; 
        for (auto it = m_keys.begin(); it != m_keys.end(); ++it) {
            if (it->second->GetState() == QKDKey::READY) { 
                totalReadyKeyCount += it->second->GetSizeInBits();
                NS_LOG_FUNCTION(this << "id:" << it->second->GetId() << "\t size:" << it->second->GetSizeInBits());
            }
        }
        NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit);
        NS_LOG_FUNCTION(this << "totalReadyKeyCount: " << totalReadyKeyCount);
        */
        ///////////////////////////////// TEMP TEMP TEMP /////////////////////////////////

        // >>> 3b) centrální statistika – sečti čas/deficit do TEĎ
        StatsTick_AccumulateNow();

        if (positive) {
            // přičtení
            m_stats.bitsAdded   += diffValue;   // CSV
            m_eval.bitsAdded    += diffValue;   // one-shot dump

            m_currentKeyBit     += diffValue;
            m_currentKeyBitChangeTrace(m_currentKeyBit);
            m_bitsUsedInTimePeriod += diffValue;
        } else {
            // ÚBYTEK (čerpaní) – to je ta část 3b)
            m_stats.bitsRemoved += diffValue;   // CSV
            m_eval.bitsRemoved  += diffValue;   // one-shot dump

            m_currentKeyBit     -= diffValue;
            m_currentKeyBitChangeTrace(m_currentKeyBit);
            m_bitsUsedInTimePeriod -= diffValue;
        }


        NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit);
        CheckState();
        AppendStatsRow();
    }
    

    uint32_t
    QBuffer::GetMmin() const {
        return m_minKeyBit;
    }

    uint32_t
    QBuffer::GetMmax() const {
        return m_maxKeyBit;
    }

    uint32_t
    QBuffer::GetKeyCount() const
    {
        return m_keys.size();
    }
 
    bool
    QBuffer::StoreKey(Ptr<QKDKey> key, bool fireTraces)
    {
        NS_ASSERT(!key->GetId().empty()); //Unknown bug! 

        NS_LOG_FUNCTION(this
            << "\nKey ID:\t" << key->GetId()
            << "\nKey Size:\t" << key->GetSizeInBits()
            << "\nKey Value:\t" << key->ToString() 
            << "\nGetBitCount():\t" << GetBitCount()
        );
 
        if(GetBitCount() + key->GetSizeInBits() > GetMmax()){
            NS_LOG_FUNCTION(this << "Buffer is full! Not able to add new "
                << key->GetSizeInBits() << "bits, since the current is "
                << GetBitCount() << " and max is " << GetMmax()
            );
            m_currentKeyBitChangeTrace(m_currentKeyBit);
            m_currentKeyBitIncreaseTrace(0); 
            return false;
        }

        m_keys.insert( std::make_pair(  key->GetId() ,  key) );
        NS_LOG_FUNCTION(this << "Key" << key->GetId() << "added to QBuffer");

        if(fireTraces){
            LogUpdate(key->GetSizeInBits(), true); //zakomentovano, dal jsem vyse
            //Fire total graph traces
            m_currentKeyBitIncreaseTrace(key->GetSizeInBits());
            
            
            /*
            * First CALCULATE AVERAGE TIME PERIOD OF KEY CHARGING VALUE
            */
            if(!m_chargingTimePeriods.empty()){
              m_averageKeyChargingTimePeriod = accumulate(
                m_chargingTimePeriods.begin(),
                m_chargingTimePeriods.end(), 0.0
              ) / m_chargingTimePeriods.size();
            }else
              m_averageKeyChargingTimePeriod = 0;

            m_averageKeyChargingTimePeriodTrace(m_averageKeyChargingTimePeriod);
            NS_LOG_DEBUG(this << " m_averageKeyChargingTimePeriod: " << m_averageKeyChargingTimePeriod );
            NS_LOG_DEBUG(this << " m_chargingTimePeriods.size(): " << m_chargingTimePeriods.size() );

            /**
            * Second, add new value to vector of previous values
            */
            if(!m_chargingTimePeriods.empty() && m_maxNumberOfRecordedKeyChargingTimePeriods){
                while( m_chargingTimePeriods.size() > m_maxNumberOfRecordedKeyChargingTimePeriods ){
                    m_chargingTimePeriods.pop_back();
                }
            }

            int64_t currentTime = Simulator::Now().GetMilliSeconds();
            int64_t tempPeriod = currentTime - m_lastKeyChargingTimeStamp;
            m_chargingTimePeriods.insert( m_chargingTimePeriods.begin(), tempPeriod );
            m_lastKeyChargingTimeDuration = tempPeriod;
            m_lastKeyChargingTimeStamp = currentTime;
            NS_LOG_DEBUG(this << " m_lastKeyChargingTimeStamp: " << m_lastKeyChargingTimeStamp );
            NS_LOG_DEBUG(this << " m_lastKeyChargingTimeDuration: " << m_lastKeyChargingTimeDuration );

            //////////////////////////////////////////////////////////////////////////////////

            m_period = m_noEntry - m_noAddNewValue;
            m_noAddNewValue = m_noEntry;
            m_bitsChargedInTimePeriod += key->GetSizeInBits();
            KeyCalculation();
        }

        return true;
    }


//NOTE: Function is allowed to return NULL value. Processing is left to the KM.
//17.3.
/*
    Ptr<QKDKey>
    QBuffer::GetKey(std::string keyId, bool fireTraces)
    {
        Ptr<QKDKey> key {NULL};
        if(!keyId.empty())
        { //Return requested key if found
            NS_LOG_FUNCTION(this << "keyId:\t" << keyId);
            auto a = m_keys.find(keyId);
            //if(a != m_keys.end())
            //{
            //    key = a->second;
            //    DestroyKey(keyId);
                //Fire traces
            //    NS_LOG_FUNCTION(this << key->GetId() << key->GetSizeInBits());
            //    if(fireTraces) {
            //        LogUpdate(key->GetSizeInBits(), false);
                    //Fire total graph traces
            //        m_currentKeyBitDecreaseTrace(key->GetSizeInBits());
            //    }
           // }*

            ////////////////
           if (a != m_keys.end())
            {
                Ptr<QKDKey> candidate = a->second;
                uint32_t bits = candidate->GetSizeInBits ();

                if (!CanServe (bits))
                {
                    NS_LOG_INFO (this << " QBuffer::GetKey(id=" << keyId
                                    << ") refused by threshold: level=" << m_currentKeyBit
                                    << " thr=" << m_thresholdKeyBit
                                    << " bits=" << bits);

                    //////////////6.1.26//////////
                    m_serveDecisionTrace(false, bits, m_currentKeyBit, m_thresholdKeyBit);

                    m_stats.serveRefusedCount++;
                    m_stats.serveRefusedBits += bits;
                    /////////////////////////////

                    return nullptr;   // klíč NEPŘESUNEME z QBufferu do SBufferu
                }

                key = candidate;
                DestroyKey (keyId);
                //////////////6.1.26//////////
                m_serveDecisionTrace(true, bits, m_currentKeyBit, m_thresholdKeyBit);

                m_stats.serveAllowedCount++;
                m_stats.serveAllowedBits += bits;
                //////////////////////////////

                NS_LOG_FUNCTION (this << key->GetId () << key->GetSizeInBits ());
                if (fireTraces)
                {
                    LogUpdate (key->GetSizeInBits (), false);
                    m_currentKeyBitDecreaseTrace (key->GetSizeInBits ());
                }
            }
            ///////////////////

            
            else
                NS_LOG_DEBUG(this << "not found " << keyId);

        }else{ //Return random key from QBuffer
            NS_LOG_FUNCTION(this << "keyId:\t" << keyId <<  "\t *random" << GetKeyCount());
            std::unordered_map< std::string, Ptr <QKDKey> >::iterator random_it;
            uint32_t keyCount = GetKeyCount();
            if(keyCount  >= 1)
            {   //If QBuffer is not empty select a random key
                if(keyCount == 1)
                {
                    random_it = m_keys.begin();
                } else{
                    random_it = std::next(std::begin(m_keys), std::rand()%keyCount);
                }
                
                
                //key = random_it->second;
                //DestroyKey(key->GetId());
                //Fire traces
                //NS_LOG_FUNCTION(this << key->GetId() << key->GetSizeInBits());
                //if(fireTraces) {
                 //   LogUpdate(key->GetSizeInBits(), false); 
                    //Fire total graph traces
                //    m_currentKeyBitDecreaseTrace(key->GetSizeInBits());
                //}
                ///
                key = random_it->second;
                uint32_t bits = key->GetSizeInBits ();

                if (!CanServe (bits))
                {
                    NS_LOG_INFO (this << " QBuffer::GetKey(random) refused by threshold:"
                                    << " level=" << m_currentKeyBit
                                    << " thr="   << m_thresholdKeyBit
                                    << " bits="  << bits);

                    //////////////6.1.26//////////
                    m_serveDecisionTrace(false, bits, m_currentKeyBit, m_thresholdKeyBit);

                    m_stats.serveRefusedCount++;
                    m_stats.serveRefusedBits += bits;
                    /////////////////////////////
                    return nullptr;
                }

                //////////////6.1.26//////////
                m_serveDecisionTrace(true, bits, m_currentKeyBit, m_thresholdKeyBit);

                m_stats.serveAllowedCount++;
                m_stats.serveAllowedBits += bits;
                ////////////////////////////

                DestroyKey (key->GetId ());
                NS_LOG_FUNCTION (this << key->GetId () << key->GetSizeInBits ());
                if (fireTraces)
                {
                    LogUpdate (key->GetSizeInBits (), false);
                    m_currentKeyBitDecreaseTrace (key->GetSizeInBits ());
                }
                //


            }else
                NS_LOG_FUNCTION(this << "QBuffer is empty");

        }

        std::cout << "[QBuf@" << this << "] GetKey(id=" << keyId
               << ", fire=" << fireTraces
               << ") cnt=" << GetKeyCount()
               << " level=" << m_currentKeyBit << std::endl;


        return key;
    }*/

    //17.3.
    Ptr<QKDKey>
    QBuffer::GetKey(std::string keyId, bool fireTraces, ServeReason reason)
    {
        Ptr<QKDKey> key {NULL};
        if(!keyId.empty())
        { //Return requested key if found
            NS_LOG_FUNCTION(this << "keyId:\t" << keyId);
            auto a = m_keys.find(keyId);

            if (a != m_keys.end())
            {
                Ptr<QKDKey> candidate = a->second;
                uint32_t bits = candidate->GetSizeInBits ();

                if (!CanServe(bits, reason))
                {
                    NS_LOG_INFO(this << " QBuffer::GetKey(id=" << keyId
                                    << ") refused by threshold: level=" << m_currentKeyBit
                                    << " thr=" << m_thresholdKeyBit
                                    << " bits=" << bits);

                    m_serveDecisionTrace(false, bits, m_currentKeyBit, m_thresholdKeyBit);
                    m_stats.serveRefusedCount++;
                    m_stats.serveRefusedBits += bits;

                    return nullptr;
                }

                key = candidate;
                DestroyKey(keyId);

                m_serveDecisionTrace(true, bits, m_currentKeyBit, m_thresholdKeyBit);
                m_stats.serveAllowedCount++;
                m_stats.serveAllowedBits += bits;

                NS_LOG_FUNCTION(this << key->GetId() << key->GetSizeInBits());
                if (fireTraces)
                {
                    LogUpdate(key->GetSizeInBits(), false);
                    m_currentKeyBitDecreaseTrace(key->GetSizeInBits());
                }
            }
            else
            {
                NS_LOG_DEBUG(this << "not found " << keyId);
            }

        } else { //Return random key from QBuffer
            NS_LOG_FUNCTION(this << "keyId:\t" << keyId <<  "\t *random" << GetKeyCount());
            std::unordered_map<std::string, Ptr<QKDKey>>::iterator random_it;
            uint32_t keyCount = GetKeyCount();

            if (keyCount >= 1)
            {
                if (keyCount == 1)
                {
                    random_it = m_keys.begin();
                }
                else
                {
                    random_it = std::next(std::begin(m_keys), std::rand() % keyCount);
                }

                key = random_it->second;
                uint32_t bits = key->GetSizeInBits();

                if (!CanServe(bits, reason))
                {
                    NS_LOG_INFO(this << " QBuffer::GetKey(random) refused by threshold:"
                                    << " level=" << m_currentKeyBit
                                    << " thr="   << m_thresholdKeyBit
                                    << " bits="  << bits);

                    m_serveDecisionTrace(false, bits, m_currentKeyBit, m_thresholdKeyBit);
                    m_stats.serveRefusedCount++;
                    m_stats.serveRefusedBits += bits;
                    return nullptr;
                }

                m_serveDecisionTrace(true, bits, m_currentKeyBit, m_thresholdKeyBit);
                m_stats.serveAllowedCount++;
                m_stats.serveAllowedBits += bits;

                DestroyKey(key->GetId());
                NS_LOG_FUNCTION(this << key->GetId() << key->GetSizeInBits());
                if (fireTraces)
                {
                    LogUpdate(key->GetSizeInBits(), false);
                    m_currentKeyBitDecreaseTrace(key->GetSizeInBits());
                }
            }
            else
            {
                NS_LOG_FUNCTION(this << "QBuffer is empty");
            }
        }

        std::cout << "[QBuf@" << this << "] GetKey(id=" << keyId
                << ", fire=" << fireTraces
                << ", reason=" << (reason == ServeReason::RELAY_FEED ? "RELAY_FEED" : "LOCAL_FILL")
                << ") cnt=" << GetKeyCount()
                << " level=" << m_currentKeyBit << std::endl;

        return key;
    }

    Ptr<QKDKey>
    QBuffer::GetKey(std::string keyId, bool fireTraces)
    {
        return GetKey(keyId, fireTraces, ServeReason::LOCAL_FILL);
    }
    /////////////////17.3.

   
    // Malý helper pro ořez 0..1 (bez <algorithm>)
    static inline double Clamp01(double x) { return x < 0.0 ? 0.0 : (x > 1.0 ? 1.0 : x); }


    void
    QBuffer::AdaptiveUpdate()
    {
        //pro mene logu
        /*std::cout << "[ADAPT CALL] node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
          << " time=" << Simulator::Now().GetSeconds()
          << " level=" << m_currentKeyBit
          << std::endl;*/

        ///edge

        static std::unordered_set<const ns3::QBuffer*> s_init;
        if (s_init.insert(this).second)
        {
            m_lastBufferLevel = m_currentKeyBit;
            m_adaptEvent = Simulator::Schedule(Seconds(m_kaiPeriod), &QBuffer::AdaptiveUpdate, this);
            return;
        }
        static int dbgCount = 0;
        if (dbgCount < 200) { // omezit spam
        std::cout << "[ADAPT-TICK] t=" << Simulator::Now().GetSeconds()
                    << " node=" << GetObject<Node>()
                    << " idx=" << GetIndex()
                    << " status=" << m_status
                    << " level=" << m_currentKeyBit
                    << " thr=" << m_thresholdKeyBit
                    << " cap=" << m_maxThresholdCap
                    << " max=" << m_maxKeyBit
                    << " enAdapt=" << m_enableAdaptiveThreshold
                    << " enKai=" << m_enableKai
                    << " enEwma=" << m_enableEwma
                    << std::endl;
        dbgCount++;
        }
        //

        //edge
        static bool initialized = false;
        if (!initialized)
        {
            m_lastBufferLevel = m_currentKeyBit;
            initialized = true;
            return; // první tick jen inicializuje historii, neadaptuje
        }
        //
        
        // 1) Delta od posledního tiknutí (bits za periodu)
        const int32_t delta = static_cast<int32_t>(m_currentKeyBit)
                            - static_cast<int32_t>(m_lastBufferLevel);

        // ---------------------------------------------------------------------
        // 2) Trend signál pro adaptaci:
        //    A2: EWMA(delta)
        //    A1: raw delta (bez vyhlazení)  -> ale stále ukládáme do m_emaBufferDelta,
        //         aby logy a trace dávaly smysl i bez EWMA
        // ---------------------------------------------------------------------
        double trend = static_cast<double>(delta);

        if (m_enableEwma)
        {
            m_emaBufferDelta = m_ewmaAlpha * trend + (1.0 - m_ewmaAlpha) * m_emaBufferDelta;
            trend = m_emaBufferDelta; // A2: vyhlazený trend
        }
        else
        {
            // A1: žádné EWMA => "trend" je raw delta, ulož i do m_emaBufferDelta
            m_emaBufferDelta = trend;
        }

        // Trace vždy (ať je vidět rozdíl A1 vs A2 i v exportech)
        m_ewmaDeltaChangeTrace(m_emaBufferDelta);

        // ---------------------------------------------------------------------
        // 3) KAI (rezerva normalizovaná do [0..1] nad prahem až do "cap")
        //    DŮLEŽITÉ: cap ber konzistentně stejně jako v adaptaci
        // ---------------------------------------------------------------------
        if (m_enableKai)
        {
            const uint32_t capAbs = (m_maxThresholdCap != 0) ? m_maxThresholdCap : m_maxKeyBit;
            const uint32_t denom  = (capAbs > m_thresholdKeyBit) ? (capAbs - m_thresholdKeyBit) : 1u;
            const uint32_t avail  = (m_currentKeyBit > m_thresholdKeyBit) ? (m_currentKeyBit - m_thresholdKeyBit) : 0u;

            m_kai = Clamp01(static_cast<double>(avail) / static_cast<double>(denom));
            m_kaiChangeTrace(m_kai);
        }

        // ------------------------------------------------------------
        // Manual threshold hold:
        // after relay pulse lowered Mthr globally, keep this threshold
        // stable for the feeder cooldown window.
        // ------------------------------------------------------------
        if (Simulator::Now().GetSeconds() < m_manualThresholdHoldUntilSec)
        {
            m_lastBufferLevel = m_currentKeyBit;

            if (m_enableStats)
            {
                StatsTick_AccumulateNow();
                AppendStatsRow();
            }

            m_adaptEvent = Simulator::Schedule(Seconds(m_kaiPeriod),
                                            &QBuffer::AdaptiveUpdate,
                                            this);
            return;
        }

        ///////edge
        // ---------------------------------------------------------------------
        // GUARD: Nespouštěj adaptaci během CHARGING/EMPTY.
        // V těchto stavech je level < threshold => kai≈0 a adaptace by zvedala thr "z ničeho".
        // ---------------------------------------------------------------------
        if (m_status == QBuffer::QSTATUS_CHARGING || m_status == QBuffer::QSTATUS_EMPTY)
        {
            // jen reschedule a aktualizuj historii
            m_lastBufferLevel = m_currentKeyBit;

            if (m_enableStats)
            {
                StatsTick_AccumulateNow();
                AppendStatsRow();
            }

            m_adaptEvent = Simulator::Schedule(Seconds(m_kaiPeriod), &QBuffer::AdaptiveUpdate, this);
            return;
        }
        ////////////

        // --- debug (klidně si nech, jen to nebude lhát v A1) ---
        NS_LOG_DEBUG(this << " kai=" << m_kai << " trend=" << trend
                        << " level=" << m_currentKeyBit << " thr=" << m_thresholdKeyBit);

        // ---------------------------------------------------------------------
        // 4) Jádro adaptace
        // ---------------------------------------------------------------------
        if (m_enableAdaptiveThreshold)
        {
            const uint32_t cap       = (m_maxThresholdCap != 0) ? m_maxThresholdCap : m_maxKeyBit;
            const uint32_t guardLine = m_thresholdKeyBit + m_guardZoneBits;

            const uint32_t guardLineSlow = m_thresholdKeyBit + 2 * m_guardZoneBits; //2.3.

            const bool crossedDownIntoGuard =
                (m_lastBufferLevel > guardLine) && (m_currentKeyBit <= guardLine);

            ////edge

            // "soft" crossing: stačí, že jsme byli nad THR (ne nutně nad guardLine) a teď jsme v guardu.
            // Tohle je přesně to, co edge linky často dělají při proměnlivém SKR.
            const bool crossedDownIntoGuardSoft =
                (m_lastBufferLevel > m_thresholdKeyBit) && (m_currentKeyBit <= guardLine);


            const bool inGuardNow = (m_currentKeyBit <= guardLine);

            // "Skutečný pokles" – FAST raise má smysl jen když inventář reálně klesá,
            // ne když je prázdno / nabíjí se / start simulace.
            const int64_t dM = static_cast<int64_t>(m_currentKeyBit) - static_cast<int64_t>(m_lastBufferLevel);
            const bool fallingNow = (dM < 0);
            ////    

            // A1 = KAI only (KAI zapnuto, EWMA vypnuto)
            const bool kaiOnlyMode = (m_enableKai && !m_enableEwma);

            ////////
            std::cout << "[ADAPT] t=" << Simulator::Now().GetSeconds()
            << " status=" << m_status
            << " kaiOnly=" << kaiOnlyMode
            << " enKai=" << m_enableKai
            << " enEwma=" << m_enableEwma
            << " enAdapt=" << m_enableAdaptiveThreshold
            << " level=" << m_currentKeyBit
            << " last=" << m_lastBufferLevel
            << " thr=" << m_thresholdKeyBit
            << " base=" << m_thresholdBase
            << " capAbs=" << ((m_maxThresholdCap!=0)?m_maxThresholdCap:m_maxKeyBit)
            << " guard=" << m_guardZoneBits
            << " guardLine=" << (m_thresholdKeyBit + m_guardZoneBits)
            << " crossed=" << crossedDownIntoGuard
            << " kai=" << m_kai
            << " trend=" << trend
            << " negCnt=" << m_adaptNegCount
            << " posCnt=" << m_adaptPosCount
            << std::endl;
            ////////

            if (kaiOnlyMode)
            {
                // -------------------------
                // A1: KAI-only adaptace (bez EWMA)
                // "tuning":
                //  - step škáluj podle toho, jak moc jsi mimo (severity)
                //  - LOWER dělej jen když je dost headroom (aby to nevypadalo tupě/ploše)
                // -------------------------

                // pomocné severity (0..1)
                const double lowSeverity  = (m_kaiLow  > 0.0) ? Clamp01((m_kaiLow  - m_kai) / m_kaiLow) : 1.0;
                const double highSeverity = (m_kaiHigh < 1.0) ? Clamp01((m_kai - m_kaiHigh) / (1.0 - m_kaiHigh)) : 1.0;

                // FAST: spadli jsme do guard zóny a KAI je nízké -> rychle zvedni práh
                //if (crossedDownIntoGuard && (m_kai <= m_kaiLow))
                //if (crossedDownIntoGuard && (m_kai <= m_kaiLow))
                ///edge
                if (crossedDownIntoGuardSoft && (m_kai <= m_kaiLow))
                {
                    // agresivnější když je KAI hodně nízké
                    const uint32_t rawStep = static_cast<uint32_t>(std::ceil(m_adaptStepBits * (0.8 + 0.8 * lowSeverity)));
                    const uint32_t step    = std::min(rawStep, cap - m_thresholdKeyBit); 

                    //const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);

                    if (step > 0)
                    {
                        const uint32_t old = m_thresholdKeyBit;
                        m_thresholdKeyBit += step;

                        /////////
                        std:: cout << "[QBUF:init] node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " thr=" << m_thresholdKeyBit
                        << " cap=" << m_maxThresholdCap
                        << " max=" << m_maxKeyBit
                        << " adapt=" << m_enableAdaptiveThreshold
                        << " kai=" << m_enableKai
                        << " ewma=" << m_enableEwma
                        << " alpha=" << m_ewmaAlpha
                        << " step=" << m_adaptStepBits
                        << " trendCnt=" << m_adaptTrendCountForAction
                        << " guard=" << m_guardZoneBits;

                        /*std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << " kai=" << m_kai
                        << " trend=" << trend
                        << std::endl;*/


                        std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << std::endl;
                        ////////

                        m_stats.thrUpdateCount++;
                        m_stats.thrAmplitudeAcc += step;
                        m_stats.thrRaiseCount++;
                        m_eval.thrRaiseCount++;

                        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                        NS_LOG_INFO(this << " A1(KAI-only) FAST +" << step
                                        << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                    }
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
                // SLOW RAISE: KAI nízké + jsme v guard/okoli guard => po N tikech zvedni práh
                //else if ((m_kai < m_kaiLow) &&
                //        (m_currentKeyBit <= guardLine) &&
                //        (m_thresholdKeyBit < cap))
                else if ((m_kai < m_kaiLow) &&
                        (m_currentKeyBit <= guardLine) &&
                        (m_thresholdKeyBit < cap))
                {
                    if (++m_adaptNegCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t rawStep = static_cast<uint32_t>(std::ceil(m_adaptStepBits * (0.5 + 0.7 * lowSeverity)));
                        const uint32_t step    = std::min(rawStep, cap - m_thresholdKeyBit);

                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit += step;

                            ////////////
                            std:: cout << "[QBUF:init] node=" << GetObject<Node>()
                            << " idx=" << GetIndex()
                            << " thr=" << m_thresholdKeyBit
                            << " cap=" << m_maxThresholdCap
                            << " max=" << m_maxKeyBit
                            << " adapt=" << m_enableAdaptiveThreshold
                            << " kai=" << m_enableKai
                            << " ewma=" << m_enableEwma
                            << " alpha=" << m_ewmaAlpha
                            << " step=" << m_adaptStepBits
                            << " trendCnt=" << m_adaptTrendCountForAction
                            << " guard=" << m_guardZoneBits;

                            std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << std::endl;
                                                ////////////

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrRaiseCount++;
                            m_eval.thrRaiseCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A1(KAI-only) +" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                // SLOW LOWER: KAI vysoké -> sniž práh směrem k base,
                // ale jen když je opravdu dost klíčů nad guard (headroom)
                //else if ((m_kai > m_kaiHigh) &&
                //        (m_thresholdKeyBit > m_thresholdBase) &&
                //        (m_currentKeyBit > (guardLine + m_guardZoneBits))) // headroom
                else if ((m_kai > m_kaiHigh) &&
                        (m_thresholdKeyBit > m_thresholdBase) &&
                        (m_currentKeyBit > (guardLine + m_guardZoneBits)))
                {
                    if (++m_adaptPosCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t rawStep = static_cast<uint32_t>(std::ceil(m_adaptStepBits * (0.35 + 0.65 * highSeverity)));
                        const uint32_t step    = std::min(rawStep, m_thresholdKeyBit - m_thresholdBase);

                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit -= step;

                            /////////////////
                            std:: cout << "[QBUF:init] node=" << GetObject<Node>()
                            << " idx=" << GetIndex()
                            << " thr=" << m_thresholdKeyBit
                            << " cap=" << m_maxThresholdCap
                            << " max=" << m_maxKeyBit
                            << " adapt=" << m_enableAdaptiveThreshold
                            << " kai=" << m_enableKai
                            << " ewma=" << m_enableEwma
                            << " alpha=" << m_ewmaAlpha
                            << " step=" << m_adaptStepBits
                            << " trendCnt=" << m_adaptTrendCountForAction
                            << " guard=" << m_guardZoneBits;

                            std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << std::endl;
                            ///////////

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrLowerCount++;
                            m_eval.thrLowerCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A1(KAI-only) -" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                /*else
                {
                    m_adaptNegCount = m_adaptPosCount = 0;
                }*/
                else
                {
                    if (m_adaptNegCount > 0) { --m_adaptNegCount; }
                    if (m_adaptPosCount > 0) { --m_adaptPosCount; }
                }

            }
            else
            {   
                // -------------------------
                // A2: EWMA(trend) režim
                // FIX: zvyšování prahu musí reagovat na nízké KAI (nízký headroom),
                // ne pouze na trend<0. U proměnlivého SKR může být trend kladný,
                // i když buffer "líže" Mthr.
                // -------------------------

                // FAST RAISE: spadli jsme do guard zóny + KAI je nízké
                /*if (crossedDownIntoGuard && (m_kai <= m_kaiLow))
                {
                    const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                    if (step > 0)
                    {
                        const uint32_t old = m_thresholdKeyBit;
                        m_thresholdKeyBit += step;

                        m_stats.thrUpdateCount++;
                        m_stats.thrAmplitudeAcc += step;
                        m_stats.thrRaiseCount++;
                        m_eval.thrRaiseCount++;

                        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                        NS_LOG_INFO(this << " A2(EWMA) FAST +" << step
                                        << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                    }
                    m_adaptNegCount = m_adaptPosCount = 0;
                }*/  //2.3
                //2.3.
                if (crossedDownIntoGuard && (m_kai <= m_kaiLow))
                {
                    // kolik bitů chybí do guardLine (tj. jak moc "lížeme" práh)
                    const uint32_t deficit = (m_currentKeyBit < guardLine) ? (guardLine - m_currentKeyBit) : 0u;

                    // krok nesmí být větší než deficit ani než zbývající prostor do capu
                    uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                    step = std::min(step, deficit);

                    if (step > 0)
                    {
                        const uint32_t old = m_thresholdKeyBit;
                        m_thresholdKeyBit += step;

                        m_stats.thrUpdateCount++;
                        m_stats.thrAmplitudeAcc += step;
                        m_stats.thrRaiseCount++;
                        m_eval.thrRaiseCount++;

                        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                        NS_LOG_INFO(this << " A2(EWMA) FAST +" << step
                                        << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                    }
                    m_adaptNegCount = m_adaptPosCount = 0;
                }

                // SLOW RAISE: KAI je nízké a jsme v guard zóně (bez ohledu na trend)
                /*else if ((m_kai < m_kaiLow) && (m_currentKeyBit <= guardLine) && (m_thresholdKeyBit < cap))
                {
                    if (++m_adaptNegCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit += step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrRaiseCount++;
                            m_eval.thrRaiseCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) +" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }*/ //2.3
                //else if ((m_kai < m_kaiLow) && (m_currentKeyBit <= guardLine) && (m_thresholdKeyBit < cap))
                else if ((m_kai < m_kaiLow) && (m_currentKeyBit <= guardLineSlow) && (m_thresholdKeyBit < cap))
                {
                    if (++m_adaptNegCount >= m_adaptTrendCountForAction)
                    {
                        //const uint32_t deficit = (m_currentKeyBit < guardLine) ? (guardLine - m_currentKeyBit) : 0u;
                        const uint32_t deficit = (m_currentKeyBit < guardLineSlow) ? (guardLineSlow - m_currentKeyBit) : 0u;

                        uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                        step = std::min(step, deficit);

                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit += step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrRaiseCount++;
                            m_eval.thrRaiseCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) +" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }

                // LOWER nech klidně trendově (to je ok)
                else if (trend > 0.0 && (m_kai > m_kaiHigh) && m_thresholdKeyBit > m_thresholdBase)
                {
                    if (++m_adaptPosCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, m_thresholdKeyBit - m_thresholdBase);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit -= step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrLowerCount++;
                            m_eval.thrLowerCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) -" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                else
                {
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
                /*
                // -------------------------
                // A2: EWMA(trend) režim (ponechávám logiku jak ji máš)
                // -------------------------
                //if (crossedDownIntoGuard && trend <= 0.0)
                //edge
                if (crossedDownIntoGuardSoft && trend <= 0.0)
                {
                    const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                    if (step > 0)
                    {
                        const uint32_t old = m_thresholdKeyBit;
                        m_thresholdKeyBit += step;

                        ////////////
                        std:: cout << "[QBUF:init] node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " thr=" << m_thresholdKeyBit
                        << " cap=" << m_maxThresholdCap
                        << " max=" << m_maxKeyBit
                        << " adapt=" << m_enableAdaptiveThreshold
                        << " kai=" << m_enableKai
                        << " ewma=" << m_enableEwma
                        << " alpha=" << m_ewmaAlpha
                        << " step=" << m_adaptStepBits
                        << " trendCnt=" << m_adaptTrendCountForAction
                        << " guard=" << m_guardZoneBits;

                        std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << std::endl;
                        ///////////

                        m_stats.thrUpdateCount++;
                        m_stats.thrAmplitudeAcc += step;
                        m_stats.thrRaiseCount++;
                        m_eval.thrRaiseCount++;

                        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                        NS_LOG_INFO(this << " A2(EWMA) FAST +" << step
                                        << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                    }
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
                //else if (trend < 0.0 && m_currentKeyBit <= guardLine && m_thresholdKeyBit < cap)
                //edge
                else if (trend <= 0.0 && m_currentKeyBit <= guardLine && m_thresholdKeyBit < cap)
                {
                    if (++m_adaptNegCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit += step;

                            ///////////
                            std:: cout << "[QBUF:init] node=" << GetObject<Node>()
                            << " idx=" << GetIndex()
                            << " thr=" << m_thresholdKeyBit
                            << " cap=" << m_maxThresholdCap
                            << " max=" << m_maxKeyBit
                            << " adapt=" << m_enableAdaptiveThreshold
                            << " kai=" << m_enableKai
                            << " ewma=" << m_enableEwma
                            << " alpha=" << m_ewmaAlpha
                            << " step=" << m_adaptStepBits
                            << " trendCnt=" << m_adaptTrendCountForAction
                            << " guard=" << m_guardZoneBits;

                            std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << std::endl;
                            //////////

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrRaiseCount++;
                            m_eval.thrRaiseCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) +" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                ////////////////

                else if (trend > 0.0 && m_thresholdKeyBit > m_thresholdBase)
                {
                    if (++m_adaptPosCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, m_thresholdKeyBit - m_thresholdBase);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit -= step;

                            ////////////
                            std:: cout << "[QBUF:init] node=" << GetObject<Node>()
                            << " idx=" << GetIndex()
                            << " thr=" << m_thresholdKeyBit
                            << " cap=" << m_maxThresholdCap
                            << " max=" << m_maxKeyBit
                            << " adapt=" << m_enableAdaptiveThreshold
                            << " kai=" << m_enableKai
                            << " ewma=" << m_enableEwma
                            << " alpha=" << m_ewmaAlpha
                            << " step=" << m_adaptStepBits
                            << " trendCnt=" << m_adaptTrendCountForAction
                            << " guard=" << m_guardZoneBits;

                            std::cout << "[THR-CHG] t=" << Simulator::Now().GetSeconds()
                        << " node=" << GetObject<Node>()
                        << " idx=" << GetIndex()
                        << " old=" << old
                        << " new=" << m_thresholdKeyBit
                        << " step=" << step
                        << " level=" << m_currentKeyBit
                        << std::endl;
                            /////////

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrLowerCount++;
                            m_eval.thrLowerCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) -" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                else
                {
                    m_adaptNegCount = m_adaptPosCount = 0;
                }*/
            }
        }
        else
        {
            m_adaptNegCount = m_adaptPosCount = 0;
        }

        if (m_enableStats)
        {
            StatsTick_AccumulateNow();
            AppendStatsRow();
        }

        // reschedule
        m_lastBufferLevel = m_currentKeyBit;
        m_adaptEvent = Simulator::Schedule(Seconds(m_kaiPeriod), &QBuffer::AdaptiveUpdate, this);
    }





    /*
    void
    QBuffer::AdaptiveUpdate()
    {
        // 1) Delta od posledního tiknutí (bits za periodu)
        const int32_t delta = static_cast<int32_t>(m_currentKeyBit)
                            - static_cast<int32_t>(m_lastBufferLevel);

        // Trend pro rozhodování:
        // - A2: EWMA (vyhlazený)
        // - A1: raw delta (okamžitý)

        ///27.12
        // 2) Trend, který používá adaptace:
        //    A2: EWMA(delta)
        //    A1: raw delta (bez vyhlazení)
        //double trend = static_cast<double>(delta);
        ///


        ///logy

        NS_LOG_DEBUG(this << " kai=" << m_kai << " ema=" << m_emaBufferDelta
                    << " level=" << m_currentKeyBit << " thr=" << m_thresholdKeyBit);

        std::cout << this << " kai=" << m_kai << " ema=" << m_emaBufferDelta
                    << " level=" << m_currentKeyBit << " thr=" << m_thresholdKeyBit << '\n';

        std::cout << "QBuffer " 
              << " AdaptiveUpdate t=" << Simulator::Now().GetSeconds()
              << "s thr=" << m_thresholdKeyBit
              << " level=" << m_currentKeyBit << '\n';

        ///////////////27. 12.
        // 2) EWMA trend (A2) / raw trend (A1)
        // 2) Trend pro řízení adaptace (A1=delta, A2=EWMA(delta))
        //double trend = static_cast<double>(delta); // A1 default: bez EWMA -> raw delta
        // Trend signál pro adaptaci: EWMA pokud je zapnutá, jinak "raw" delta

        double trend = m_enableEwma ? m_emaBufferDelta : static_cast<double>(delta);


        if (m_enableEwma)
        {
            m_emaBufferDelta = m_ewmaAlpha * static_cast<double>(delta)
                            + (1.0 - m_ewmaAlpha) * m_emaBufferDelta;
            trend = m_emaBufferDelta;               // A2: vyhlazený trend
        }
        if (m_enableEwma)
        {
            trend = m_emaBufferDelta;
        }

        else
        {
            // A1: žádné EWMA -> drž v m_emaBufferDelta raw delta, ať logy/traces dávají smysl
            //m_emaBufferDelta = static_cast<double>(delta);
            trend = m_emaBufferDelta;
        }

        // trace vždy (ať vidíš rozdíl i v A1 vs A2)
        m_ewmaDeltaChangeTrace(m_emaBufferDelta);

        ////////////

        // 3) KAI (rezerva normalizovaná k [Mthr .. cap])
        if (m_enableKai)
        {
            const uint32_t cap   = (m_maxThresholdCap > m_thresholdKeyBit)
                                ? (m_maxThresholdCap - m_thresholdKeyBit) : 1u;
            const uint32_t avail = (m_currentKeyBit > m_thresholdKeyBit)
                                ? (m_currentKeyBit - m_thresholdKeyBit) : 0u;
            m_kai = std::max(0.0, std::min(1.0, static_cast<double>(avail) / cap));
            m_kaiChangeTrace(m_kai); // trace double
        }

        if (m_enableAdaptiveThreshold)
        {
            const uint32_t cap       = (m_maxThresholdCap != 0) ? m_maxThresholdCap : m_maxKeyBit;
            const uint32_t guardLine = m_thresholdKeyBit + m_guardZoneBits;

            const bool crossedDownIntoGuard =
                (m_lastBufferLevel > guardLine) && (m_currentKeyBit <= guardLine);

            // === MODE SELECT ===
            // A1 = KAI only  (EnableKai=true, EnableEwma=false)
            const bool kaiOnlyMode = (m_enableKai && !m_enableEwma);

            if (kaiOnlyMode)
            {
                // -------------------------
                // A1: KAI-only adaptace
                // -------------------------

                // FAST: spadli jsme do guard zóny a KAI je nízké -> rychle zvedni práh
                if (crossedDownIntoGuard && (m_kai <= m_kaiLow))
                {
                    const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                    if (step > 0)
                    {
                        const uint32_t old = m_thresholdKeyBit;
                        m_thresholdKeyBit += step;

                        m_stats.thrUpdateCount++;
                        m_stats.thrAmplitudeAcc += step;
                        m_stats.thrRaiseCount++;
                        m_eval.thrRaiseCount++;

                        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                        NS_LOG_INFO(this << " A1(KAI-only) FAST +" << step
                                        << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                    }
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
                // SLOW RAISE: KAI nízké a jsme blízko guard zóny -> po N tikech zvedni práh
                else if ((m_kai < m_kaiLow) &&
                        (m_currentKeyBit <= guardLine) &&
                        (m_thresholdKeyBit < cap))
                {
                    if (++m_adaptNegCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit += step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrRaiseCount++;
                            m_eval.thrRaiseCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A1(KAI-only) +" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                // SLOW LOWER: KAI vysoké -> sniž práh směrem k base (to je přesně to, co ti chybělo)
                else if ((m_kai > m_kaiHigh) && (m_thresholdKeyBit > m_thresholdBase))
                {
                    if (++m_adaptPosCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, m_thresholdKeyBit - m_thresholdBase);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit -= step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrLowerCount++;
                            m_eval.thrLowerCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A1(KAI-only) -" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                else
                {
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
            }
            else
            {
                // -------------------------
                // A2: EWMA(trend)-mode
                // -------------------------

                // FAST reakce: do guard zóny + trend dolů -> zvedni práh
                if (crossedDownIntoGuard && trend <= 0.0)
                {
                    const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                    if (step > 0)
                    {
                        const uint32_t old = m_thresholdKeyBit;
                        m_thresholdKeyBit += step;

                        m_stats.thrUpdateCount++;
                        m_stats.thrAmplitudeAcc += step;
                        m_stats.thrRaiseCount++;
                        m_eval.thrRaiseCount++;

                        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                        NS_LOG_INFO(this << " A2(EWMA) FAST +" << step
                                        << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                    }
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
                else if (trend < 0.0 && m_currentKeyBit <= guardLine && m_thresholdKeyBit < cap)
                {
                    if (++m_adaptNegCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, cap - m_thresholdKeyBit);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit += step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrRaiseCount++;
                            m_eval.thrRaiseCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) +" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                else if (trend > 0.0 && m_thresholdKeyBit > m_thresholdBase)
                {
                    if (++m_adaptPosCount >= m_adaptTrendCountForAction)
                    {
                        const uint32_t step = std::min(m_adaptStepBits, m_thresholdKeyBit - m_thresholdBase);
                        if (step > 0)
                        {
                            const uint32_t old = m_thresholdKeyBit;
                            m_thresholdKeyBit -= step;

                            m_stats.thrUpdateCount++;
                            m_stats.thrAmplitudeAcc += step;
                            m_stats.thrLowerCount++;
                            m_eval.thrLowerCount++;

                            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
                            NS_LOG_INFO(this << " A2(EWMA) -" << step
                                            << " (old=" << old << " new=" << m_thresholdKeyBit << ")");
                        }
                        m_adaptNegCount = m_adaptPosCount = 0;
                    }
                }
                else
                {
                    m_adaptNegCount = m_adaptPosCount = 0;
                }
            }
        }
        else
        {
            m_adaptNegCount = m_adaptPosCount = 0;
        }



        if (m_enableStats) 
        {
            StatsTick_AccumulateNow();
            AppendStatsRow();
        }

        std::cout << " ewmaOn=" << m_enableEwma
          << " delta=" << delta
          << " trend=" << trend
          << " ema=" << m_emaBufferDelta
          << '\n';


        // reschedule
        m_lastBufferLevel = m_currentKeyBit;
        m_adaptEvent = Simulator::Schedule(Seconds(m_kaiPeriod), &QBuffer::AdaptiveUpdate, this);


    }*/







    ////////////////////////////////////


    bool
    QBuffer::DestroyKey(std::string keyId)
    {
        NS_LOG_FUNCTION(this << keyId);
        auto it = m_keys.find(keyId);
        if(it != m_keys.end()){
            m_keys.erase(it);
            return true;
        }else{
            NS_LOG_FUNCTION(this << "Key" << keyId << "does not exist");
            return false;
        }
    }

    uint32_t
    QBuffer::GetMaxNumberOfRecordedKeyChargingTimePeriods() const
    {
        return m_maxNumberOfRecordedKeyChargingTimePeriods;
    }

    void
    QBuffer::CheckState()
    {
        NS_LOG_FUNCTION(this << m_minKeyBit << m_currentKeyBit << m_currentKeyBitPrevious << m_thresholdKeyBit << m_maxKeyBit << m_status << m_previousStatus );

    	if(m_currentKeyBit >= m_thresholdKeyBit)
        {
             NS_LOG_FUNCTION("case 1");
    		 m_status = QBuffer::QSTATUS_READY;

    	}
        else if(m_currentKeyBit < m_thresholdKeyBit && m_currentKeyBit > m_minKeyBit &&
         ((m_isRisingCurve && m_previousStatus != QBuffer::QSTATUS_READY) || m_previousStatus == QBuffer::QSTATUS_EMPTY ))
        {
             NS_LOG_FUNCTION("case 2");
    		 m_status = QBuffer::QSTATUS_CHARGING;

    	}
        else if(m_currentKeyBit < m_thresholdKeyBit && m_currentKeyBit > m_minKeyBit &&
         (m_previousStatus != QBuffer::QSTATUS_CHARGING))
         {
             NS_LOG_FUNCTION("case 3");
    		 m_status = QBuffer::QSTATUS_WARNING;

    	}
        else if(m_currentKeyBit <= m_minKeyBit)
        {
             NS_LOG_FUNCTION("case 4");
    		 m_status  = QBuffer::QSTATUS_EMPTY;
    	}
        else
        {
             NS_LOG_FUNCTION("case UNDEFINED"     << m_minKeyBit << m_currentKeyBit << m_currentKeyBitPrevious << m_thresholdKeyBit << m_maxKeyBit << m_status << m_previousStatus );
        }

        if(m_previousStatus != m_status)
        {
            NS_LOG_FUNCTION(this << "STATUS IS NOT EQUAL TO PREVIOUS STATUS" << m_previousStatus << m_status);
            NS_LOG_FUNCTION(this << m_minKeyBit << m_currentKeyBit << m_currentKeyBitPrevious << m_thresholdKeyBit << m_maxKeyBit << m_status << m_previousStatus );

            m_StatusChangeTrace(m_previousStatus);
            m_StatusChangeTrace(m_status);

            // --- ADD: přesná účetní uzávěrka starého stavu v okamžiku přepnutí ---
            if (m_stats.enabled) {
                const double now = Simulator::Now().GetSeconds();
                const double dt  = std::max(0.0, now - m_stats.tLast);
                m_stats.tLast = now;

                switch (m_previousStatus) {  // připíšeme čas tomu stavu, který právě opouštíme
                    case QBuffer::QSTATUS_READY:    m_stats.timeReady    += dt; break;
                    case QBuffer::QSTATUS_WARNING:  m_stats.timeWarning  += dt; break;
                    case QBuffer::QSTATUS_CHARGING: m_stats.timeCharging += dt; break;
                    case QBuffer::QSTATUS_EMPTY:    m_stats.timeEmpty    += dt; break;
                    default: break;
                }
                
                //////////////////////////
                //const double now = Simulator::Now().GetSeconds();

                // --- M1: výpadek (EMPTY) – začátek/koniec ---
                if (m_status == QBuffer::QSTATUS_EMPTY && m_stats.outageStartSec < 0.0) {
                    m_stats.outageStartSec = now;
                    m_stats.outageCount++;
                }
                if (m_previousStatus == QBuffer::QSTATUS_EMPTY && m_stats.outageStartSec >= 0.0) {
                    const double dur = now - m_stats.outageStartSec;
                    m_stats.outageTimeTotal += dur;
                    if (dur > m_stats.outageTimeMax) m_stats.outageTimeMax = dur;
                    m_stats.outageStartSec = -1.0;
                }

                // --- M2: recovery – od pádu z READY do návratu do READY ---
                if (m_previousStatus == QBuffer::QSTATUS_READY &&
                    (m_status == QBuffer::QSTATUS_WARNING ||
                    m_status == QBuffer::QSTATUS_CHARGING ||
                    m_status == QBuffer::QSTATUS_EMPTY))
                {
                    m_stats.recoveryStartSec = now;
                }

                if (m_status == QBuffer::QSTATUS_READY && m_stats.recoveryStartSec >= 0.0) {
                    const double rec = now - m_stats.recoveryStartSec;
                    m_stats.recoveryTimeAcc += rec;
                    m_stats.recoverySamples++;
                    if (rec > m_stats.recoveryTimeMax) m_stats.recoveryTimeMax = rec;
                    m_stats.recoveryStartSec = -1.0;
                }
                ///////////////////////////////////

            }
            // --- END ADD ---

            m_previousStatus = m_status;
        }


    }

    bool
    QBuffer::operator==(QBuffer const & o) const
    {
        return(m_bufferID == o.m_bufferID);
    }


    uint32_t
    QBuffer::GetId() const{
        NS_LOG_FUNCTION(this << m_bufferID);
        return m_bufferID ;
    }

    void
    QBuffer::InitTotalGraph() const
    {
        NS_LOG_FUNCTION(this);
        m_currentKeyBitIncreaseTrace(m_currentKeyBit); 
    }

    /**
    *   Return time value about the time duration of last key charging process
    */
    int64_t
    QBuffer::GetLastKeyChargingTimeDuration()
    {
        NS_LOG_FUNCTION(this);
        return m_lastKeyChargingTimeDuration;
    }

    /*
    *   Return time difference between the current time and time at which
    *   last key charging process finished
    */
    int64_t
    QBuffer::GetDeltaTime()
    {
        NS_LOG_FUNCTION(this);
        int64_t currentTime = Simulator::Now().GetMilliSeconds();
        return currentTime - m_lastKeyChargingTimeStamp;
    }

    double
    QBuffer::GetAverageKeyChargingTimePeriod() //@toDo nema smisla ovdje to pratiti!
    {
        NS_LOG_FUNCTION(this << m_averageKeyChargingTimePeriod);
        return m_averageKeyChargingTimePeriod;
    }

    uint32_t
    QBuffer::GetState()
    {
        NS_LOG_FUNCTION(this << m_status);
        return m_status;
    }

    uint32_t
    QBuffer::GetPreviousState()
    {
        NS_LOG_FUNCTION(this << m_previousStatus);
        return m_previousStatus;
    }

    uint32_t
    QBuffer::GetMCurrentPrevious() const
    {
        NS_LOG_FUNCTION(this << m_currentKeyBitPrevious);
        return m_currentKeyBitPrevious;
    }

    uint32_t
    QBuffer::GetMthr() const
    {
        NS_LOG_FUNCTION(this << m_thresholdKeyBit);
        return m_thresholdKeyBit;
    }


    uint32_t
    QBuffer::GetThresholdBase() const
    {
        return m_thresholdBase;
    }

    void
    QBuffer::SetThresholdBase(uint32_t thr)
    {
        const uint32_t cap =
            (m_maxThresholdCap != 0)
                ? std::min(m_maxThresholdCap, m_maxKeyBit)
                : m_maxKeyBit;

        thr = std::max(m_minKeyBit, std::min(thr, cap));

        if (m_thresholdBase == thr)
        {
            return;
        }

        m_thresholdBase = thr;

        std::cout << "[QBUF:base-thr-set]"
                << " node=" << (GetObject<Node>() ? GetObject<Node>()->GetId() : 0)
                << " idx=" << GetIndex()
                << " newBaseMthr=" << m_thresholdBase
                << std::endl;
    }


    void
    QBuffer::HoldManualThresholdFor(double sec)
    {
        const double until =
            Simulator::Now().GetSeconds() + std::max(0.0, sec);

        if (until > m_manualThresholdHoldUntilSec)
        {
            m_manualThresholdHoldUntilSec = until;
        }

        std::cout << "[QBUF:manual-thr-hold]"
                << " node=" << (GetObject<Node>() ? GetObject<Node>()->GetId() : 0)
                << " idx=" << GetIndex()
                << " holdUntil=" << m_manualThresholdHoldUntilSec
                << std::endl;
    }


    void
    QBuffer::SetMthr(uint32_t thr)
    {
        NS_LOG_FUNCTION(this << thr);
        const uint32_t old = m_thresholdKeyBit;

        const uint32_t cap =
        (m_maxThresholdCap != 0)
            ? std::min(m_maxThresholdCap, m_maxKeyBit)
            : m_maxKeyBit;

        thr = std::max(m_minKeyBit, std::min(thr, cap));

        /////////////////
        // --- SBuffer-only clamp: omez thr na "cap" (oranžová Max Threshold) ---
        // QBuffer instance se tím NEMĚNÍ (dynamic_cast pro ně vrátí nullptr)
        
        if (auto sb = dynamic_cast<SBuffer*>(this))
        {
            // effCap = minimum z (SMaxThresholdCap, SMmaxPrint, fyzické Mmax)
            uint32_t effCap = m_maxKeyBit;

            const uint32_t capA = sb->GetSMaxThresholdCap();  // může být 0
            const uint32_t capB = sb->GetSMmaxPrint();        // u tebe se kreslí jako "Max Threshold"

            if (capA != 0) effCap = std::min(effCap, capA);
            if (capB != 0) effCap = std::min(effCap, capB);

            // ještě pojistka: nikdy pod Mmin a nikdy nad effCap
            thr = std::max(m_minKeyBit, std::min(thr, effCap));
        }
        /////

        std::cout << "[QBUF:thr-set]"
        << " node="<< (GetObject<Node>()?GetObject<Node>()->GetId():0)
        << " idx=" << GetIndex()
        << " newMthr=" << thr
        << " mmax=" << GetMmax()<< '\n' << std::endl; 


        ///////////////////////////
        if (thr != old) 
        {
            const double amp = std::abs(int(thr) - int(old));
            m_stats.thrUpdateCount++;
            m_stats.thrAmplitudeAcc += std::abs(int(thr) - int(old));
            //m_thresholdKeyBit = thr;
            //m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
        }
        m_thresholdKeyBit = thr;
        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);

        // hned po m_thresholdKeyBitChangeTrace(...)
        StatsTick_AccumulateNow();
        AppendStatsRow();

    }

    void
    QBuffer::SetIndex(uint32_t index){
        NS_LOG_FUNCTION(this << index);
        m_srcNodeBufferListIndex = index;
    }

    void
    QBuffer::SetKeySize(uint32_t size){
        m_defaultKeySize = size;
    }

    uint32_t
    QBuffer::GetIndex() {
        NS_LOG_FUNCTION(this << m_srcNodeBufferListIndex);
        return m_srcNodeBufferListIndex;
    }

    uint32_t
    QBuffer::GetIndex() const {
        NS_LOG_FUNCTION(this << m_srcNodeBufferListIndex);
        return m_srcNodeBufferListIndex;
    }

} // namespace ns3
