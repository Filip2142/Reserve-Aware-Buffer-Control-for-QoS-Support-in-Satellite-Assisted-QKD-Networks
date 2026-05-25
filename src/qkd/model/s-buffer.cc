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

#include "s-buffer.h"
//#include "enum.h"

#include "ns3/enum.h"
#include "ns3/attribute.h"


namespace ns3 {

    NS_LOG_COMPONENT_DEFINE("SBuffer");

    NS_OBJECT_ENSURE_REGISTERED(SBuffer);

    TypeId
    SBuffer::GetTypeId()
    {
      static TypeId tid = TypeId("ns3::SBuffer")
        .SetParent<QBuffer>()
        .AddConstructor<SBuffer>() 
        .AddAttribute("SMinimal",
                       "The minimal amount of key material in Sbuffer (bits)",
                       UintegerValue(10),
                       MakeUintegerAccessor(&SBuffer::m_minKeyBitSBufferDefault),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("SMaximal",
                       "The maximal amount of key material in Sbuffer (bits)",
                       UintegerValue(128000),
                       MakeUintegerAccessor(&SBuffer::m_maxKeyBitSBufferDefault),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("SThreshold",
                       "The threshold amount of key material in Sbuffer (bits)",
                       UintegerValue(32000), //
                       MakeUintegerAccessor(&SBuffer::m_thresholdKeyBitSBufferDefault),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("SDefaultKeySize",
                       "The default key size of Sbuffer",
                       UintegerValue(512),
                       MakeUintegerAccessor(&SBuffer::m_defaultKeySizeSBufferDefault),
                       MakeUintegerChecker<uint32_t>())
        .AddAttribute("SMaxThresholdCap",
                        "Upper cap for adaptive threshold in SBuffer (bits); 0 disables cap",
                        UintegerValue(42000), //
                        MakeUintegerAccessor(&SBuffer::m_maxThresholdCapSBufferDefault),
                        MakeUintegerChecker<uint32_t>())
        //.AddTraceSource("SMmax_printChange",
         //               "Max threshold (cap) value for S-Buffer plotting.",
         //               ns3::MakeTraceSourceAccessor(&SBuffer::m_sMmaxPrintChangeTrace),
         //               "ns3::TracedValueCallback::Uint32")
         .AddTraceSource ("SMmax_printChange",
                 "Graph helper: prints SBuffer max-threshold (cap) to graph",
                 MakeTraceSourceAccessor (&SBuffer::m_sMmaxPrintChangeTrace),
                 "ns3::TracedValueCallback::Uint32")
        .AddAttribute("SBufferEnforceThreshold",
              "Enforce SBuffer headroom gate for fixed-size app keys",
              BooleanValue(false),
              MakeBooleanAccessor(&SBuffer::m_enforceSBufferThreshold),
              MakeBooleanChecker())
        ////////////////////////////////////////////////////////////
        .AddAttribute("EnableSAdaptiveThreshold",
        "Enable SBuffer-local KAI+EWMA threshold adaptation (LOCAL only).",
        BooleanValue(false),
        MakeBooleanAccessor(&SBuffer::m_enableSAdaptive),
        MakeBooleanChecker())

        .AddAttribute("SEwmaAlpha",
        "EWMA alpha (0..1) for SBuffer-local trend on level delta.",
        DoubleValue(0.25),
        MakeDoubleAccessor(&SBuffer::m_sEwmaAlpha),
        MakeDoubleChecker<double>(0.0, 1.0))

        .AddAttribute("SKaiLow",
        "Low reserve threshold (<= this => increase thr).",
        DoubleValue(0.25),
        MakeDoubleAccessor(&SBuffer::m_sKaiLow),
        MakeDoubleChecker<double>(0.0, 1.0))

        .AddAttribute("SKaiHigh",
        "High reserve threshold (>= this => decrease thr).",
        DoubleValue(0.70),
        MakeDoubleAccessor(&SBuffer::m_sKaiHigh),
        MakeDoubleChecker<double>(0.0, 1.0))

        .AddAttribute("SAdaptStepBits",
        "Step in bits for moving thr (0 => auto from span, aligned to key size).",
        UintegerValue(0),
        MakeUintegerAccessor(&SBuffer::m_sAdaptStepBits),
        MakeUintegerChecker<uint32_t>())

        .AddAttribute("SGuardZoneBits",
        "Minimal headroom above thr before increasing (0 => auto from base, aligned).",
        UintegerValue(0),
        MakeUintegerAccessor(&SBuffer::m_sGuardZoneBits),
        MakeUintegerChecker<uint32_t>())

        .AddAttribute("SAdaptTrendCountForAction",
        "Number of consecutive ticks with same trend required for action.",
        UintegerValue(2),
        MakeUintegerAccessor(&SBuffer::m_sTrendN),
        MakeUintegerChecker<uint32_t>())
        /////////////
        .AddAttribute ("SAdaptAvoidConsumption",
        "Avoid changing threshold around app consumption windows.",
        BooleanValue(false),
        MakeBooleanAccessor(&SBuffer::m_sAvoidDuringConsume),
        MakeBooleanChecker())

        .AddAttribute ("SAdaptGuardBeforeMs",
            "Guard window before a consume event (ms).",
            UintegerValue(2),
            MakeUintegerAccessor(&SBuffer::m_sGuardBeforeMs),
            MakeUintegerChecker<uint32_t>())

        .AddAttribute ("SAdaptGuardAfterMs",
            "Guard window after a consume event (ms).",
            UintegerValue(2),
            MakeUintegerAccessor(&SBuffer::m_sGuardAfterMs),
            MakeUintegerChecker<uint32_t>())

        .AddAttribute ("SAdaptPhaseAlpha",
            "EWMA alpha for the inter-consumption period estimate.",
            DoubleValue(0.35),
            MakeDoubleAccessor(&SBuffer::m_sPhaseAlpha),
            MakeDoubleChecker<double>(0.0, 1.0))

            ///////////////
        .AddAttribute("EnableQuietBump",
        "Increase SBuffer threshold by a fixed step after a quiet period without consumption.",
        BooleanValue(false),
        MakeBooleanAccessor(&SBuffer::m_enableQuietBump),
        MakeBooleanChecker())

        .AddAttribute("IdleQuietMs",
        "Quiet time (ms) since last consumption before applying quiet bump.",
        UintegerValue(8000),
        MakeUintegerAccessor(&SBuffer::m_idleQuietMs),
        MakeUintegerChecker<uint32_t>(1, 60000))

            .AddAttribute ("SAdaptPolicy",
                   "Preset for SBuffer-local adaptive behaviour: "
                   "0 = BASELINE (ASES), 1 = AGGRESSIVE (OTP), 2 = CONSERVATIVE.",
                   UintegerValue (1),                                 // výchozí = BASELINE (AES)
                   MakeUintegerAccessor (&SBuffer::m_policyRaw),
                   MakeUintegerChecker<uint32_t> (0, 2))

        ;
      return tid;
    }
 
    SBuffer::SBuffer()
    {
        NS_LOG_FUNCTION(this);
        m_notReadyKeyCount = 0;
        m_notReadyBitCount = 0;
        m_currentStreamIndex = 0;
        m_relayActive = false; 
    }

    
    void SBuffer::EmitSMaxTrace()
    {
        m_sMmaxPrintChangeTrace(m_sMmaxPrint);
    }


    void
    SBuffer::DoInitialize()
    {
        Object::DoInitialize();

        NS_LOG_FUNCTION(this << m_minKeyBit << m_maxKeyBit << m_thresholdKeyBit << m_defaultKeySize);

        // 1) přenes defaulty z atributů SMinimal/SMaximal/SThreshold/SDefaultKeySize
        m_minKeyBit       = m_minKeyBitSBufferDefault;
        m_maxKeyBit       = m_maxKeyBitSBufferDefault;
        m_thresholdKeyBit = m_thresholdKeyBitSBufferDefault;
        m_defaultKeySize  = m_defaultKeySizeSBufferDefault;

        NS_LOG_FUNCTION(this << m_minKeyBit << m_maxKeyBit << m_thresholdKeyBit << m_defaultKeySize);


        // --- mapování integer atributu SAdaptPolicy (0/1/2) na enum ---
        //1.12.
        switch (m_policyRaw)
        {
        case 1:  // AGGRESSIVE (OTP-like)
            m_policy = AGGRESSIVE;
            break;
        case 2:  // CONSERVATIVE
            m_policy = CONSERVATIVE;
            break;
        case 0:  // BASELINE (AES) – default
        default:
            m_policy = BASELINE;
            break;
        }

        NS_LOG_INFO ("[SBuffer::DoInitialize] SAdaptPolicy="
                     << m_policyRaw << " -> enum=" << int(m_policy));
        std::cout << "[SBuffer::DoInitialize] SAdaptPolicy="
                     << m_policyRaw << " -> enum=" << int(m_policy) << std::endl;



        // 2) cap pro SBuffer (používaný pro KAI+EWMA + graf)
        m_sMaxThresholdCap = m_maxThresholdCapSBufferDefault;   // atribut "SMaxThresholdCap"

        // --- role-based policy ---
        if (m_type == RELAY_SBUFFER)
        {
            //1.12
            //m_thresholdKeyBit = 1000;
            //m_sMaxThresholdCap = 200;
        }
        else if (m_type == LOCAL_SBUFFER)
        {
            // LOCAL: thr nesmí přes cap, pokud je cap nastavený

            // --- Init clamp: aby thr nikdy nezačínal nad cap (jinak vypadá graf špatně) ---
            if (m_sMaxThresholdCap != 0)
            {
                const uint32_t effCap = std::min(m_sMaxThresholdCap, m_maxKeyBit);
                if (m_thresholdKeyBit > effCap)
                {
                    m_thresholdKeyBit = effCap;
                }
            }

        }
        // --- konec role-based policy ---

        // 3) lokální KAI+EWMA jen pro LOCAL_SBUFFER
        if (m_type == LOCAL_SBUFFER && m_enableSAdaptive)
        {
            // zamraz base (pro normalizaci KAI)
            m_sThresholdBase = m_thresholdKeyBit;

            const uint32_t ks   = std::max<uint32_t>(m_defaultKeySize, 512u);
            const uint32_t base = m_sThresholdBase ? m_sThresholdBase : m_thresholdKeyBit;
            const uint32_t cap  = (m_sMaxThresholdCap != 0)
                                    ? std::min(m_sMaxThresholdCap, m_maxKeyBit)
                                    : m_maxKeyBit;
            const uint32_t span = (cap > base) ? (cap - base) : (base / 2u);

            if (m_sGuardZoneBits == 0)
            {
                uint32_t g = (uint32_t) std::round(0.20 * double(base)); // ~20 % base
                g -= (g % ks);
                m_sGuardZoneBits = std::max<uint32_t>(
                    ks,
                    std::min<uint32_t>(g,
                        (span/2u) - ((span/2u) % ks)));
            }

            if (m_sAdaptStepBits == 0)
            {
                uint32_t s = (uint32_t) std::round(0.25 * double(span)); // ~25 % span
                s -= (s % ks);
                m_sAdaptStepBits = std::max<uint32_t>(ks, s);
            }

            // >>> NOVÉ – profil podle SAdaptPolicy (AES/OTP/...)
            ApplyPolicyToBase();
            

            // ZAPNI SBuffer-local KAI+EWMA
            //StartSAdaptive();    // první tick za ~0.05 s (viz StartSAdaptive)
        }

        // 4) SBuffer používá Mthr jen jako SOFT indikátor stavu – žádný gate
        m_enforceSBufferThreshold = false;   // GetServeableBits() teď stejně vrací celý level
        m_enforceThreshold        = false;   // vypnout QBuffer gate pro tuto instanci SBufferu

        // volitelné, ale doporučuju: vypni QBuffer AdaptiveThreshold na SBufferu,
        // ať se ti nekříží dvě různé adaptace na jeden Mthr
        this->SetAttribute("EnableAdaptiveThreshold", BooleanValue(false));

        // 5) inicializuj QBuffer část
        QBuffer::Init(
            m_dstKmNodeId,
            m_minKeyBit,
            m_thresholdKeyBit,
            m_maxKeyBit,
            0,
            m_defaultKeySize);

        ///////////////////////////////
        // --- SBuffer: vypni QBuffer KAI/EWMA/AdaptiveUpdate (Init() to bohužel natvrdo zapíná) ---
        
        m_enableKai = false;
        m_enableEwma = false;
        m_enableAdaptiveThreshold = false;

        
        if (m_adaptEvent.IsRunning())
        {
            m_adaptEvent.Cancel();
        }

        // pro jistotu i přes atribut (není nutné, ale je to “blbuvzdorné”)
        this->SetAttribute("EnableAdaptiveThreshold", BooleanValue(false));
        

        std::cout << "[SBuffer] after Init: enableAdaptive=" << m_enableAdaptiveThreshold
          << " adaptEventRunning=" << m_adaptEvent.IsRunning() << std::endl;
        //////////////////////////////

        // 6) připrav žlutou čáru (cap) do grafu
        //m_sMmaxPrint = (m_sMaxThresholdCap != 0) ? m_sMaxThresholdCap : m_maxKeyBit;
        //Simulator::ScheduleNow(&SBuffer::EmitSMaxTrace, this);

        ///////////////////////
        // 6) cap pro SBuffer graf + clamp startovního thresold (thr nesmí nikdy začínat nad cap)
        const uint32_t effCap =
            (m_sMaxThresholdCap != 0) ? std::min(m_sMaxThresholdCap, m_maxKeyBit) : m_maxKeyBit;

        m_sMmaxPrint = effCap;
        Simulator::ScheduleNow(&SBuffer::EmitSMaxTrace, this);

        // pojistka: pokud by thr startoval nad cap, ořízni ho
        if (m_thresholdKeyBit > effCap)
        {
            m_thresholdKeyBit = effCap;
            m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
        }

        // báze pro KAI/normalizaci (po clampu!)
        m_sThresholdBase = m_thresholdKeyBit;
        m_thresholdBase  = m_thresholdKeyBit;
        //////////////////////


        // 7) interní počítadla
        m_notReadyKeyCount   = 0;
        m_notReadyBitCount   = 0;
        m_currentStreamIndex = 0;
        m_relayActive        = false;

        ///////Pridano
        ////////////////////////////////////////////////////////////////////
        // === STATS INIT (SBuffer) – aby SBuffer měl stejné metriky jako QBuffer ===
        m_bufferID = ++nBuffers;                 // chrání DumpStatsCsv před “0”
        m_currentKeyBitPrevious = 0;
        m_noEntry = 0;
        m_period = 5;
        m_noAddNewValue = 0;

        m_bitsChargedInTimePeriod = 0;
        m_bitsUsedInTimePeriod = 0;

        m_eval = PaperStats{};
        m_eval.tStartSec = m_eval.tLastSec = Simulator::Now().GetSeconds();

        // i m_stats časové značky
        m_stats.tStart = m_stats.tLast = Simulator::Now().GetSeconds();

        CheckState();

        // zapni CSV pro SBuffer, pokud je EnableStats=true (dědí se z QBuffer TypeId)
        if (m_enableStats)
        {
            EnableStats(true);
            StatsTick_AccumulateNow();
            AppendStatsRow();                      // řádek hned po initu
        }

        // periodický tick (jinak nebudeš mít state-time/deficit/headroom průběžně)
        if (m_stateLogPeriod.GetSeconds() > 0.0)
        {
            m_stateLogEv = Simulator::Schedule(Seconds(0.0), &QBuffer::PeriodicLog, this);
        }

        // dump i kdyby se destruktor nespustil
        Simulator::ScheduleDestroy(MakeEvent(&QBuffer::FlushStats, this, true));
        Simulator::ScheduleDestroy(MakeEvent(&QBuffer::DumpStatsCsv, this, std::string("summary")));

    }


    void SBuffer::NoteConsumption(uint32_t /*bits*/)
    {
        if (!m_sAvoidDuringConsume) return;

        const Time now = Simulator::Now();

        // Odhad periódy spotřeb (EWMA)
        if (m_lastConsumeTs > Seconds(0))
        {
            const Time dt = now - m_lastConsumeTs;
            if (m_consumePeriod == Seconds(0)) m_consumePeriod = dt;
            else m_consumePeriod = (1.0 - m_sPhaseAlpha) * m_consumePeriod + m_sPhaseAlpha * dt;
        }
        m_lastConsumeTs = now;

        // Zablokuj adaptaci bezprostředně po spotřebě
        m_blockAdaptUntil = now + MilliSeconds(m_sGuardAfterMs);

        // Když už je naplánovaný adapt tick, přesunout ho doprostřed intervalu
        if (m_sAdaptEvent.IsRunning())
        {
            m_sAdaptEvent.Cancel();
            Time when = (m_consumePeriod > Seconds(0))
                    ? (now + m_consumePeriod / 2)
                    : (now + MilliSeconds(m_sGuardAfterMs + 1));
            m_sAdaptEvent = Simulator::Schedule(when - now, &SBuffer::SAdaptiveTick, this);
        }


        // Po každé spotřebě znovu nastav „idle“ timeout pro SBuffer-local adaptaci

        //1.12.
        /*
        if (m_enableQuietBump && m_type == LOCAL_SBUFFER)
        {
            m_quietBumpArmed = true;      // povolíme jednorázové snížení prahu po klidu
            Simulator::Cancel(m_idleApplyEv);
            m_idleApplyEv = Simulator::Schedule(
                MilliSeconds(m_idleQuietMs),
                &SBuffer::OnIdleQuiet,
                this);
        }*/
    }




    void
    SBuffer::OnIdleQuiet ()
    {
        // 0) Jen pro LOCAL SBuffer a pokud je mechanizmus zapnutý
        if (!m_enableQuietBump || GetType () != LOCAL_SBUFFER)
        {
            return;
        }

        // 0b) Pokud už jsme bump pro aktuální „epochu“ použili, skonči
        if (!m_quietBumpArmed)
        {
            return;
        }

        Time now = Simulator::Now ();

        // 1) Musíme být opravdu v „klidové“ fázi:
        //    od poslední spotřeby musí uplynout alespoň m_idleQuietMs
        if (!m_lastConsumeTs.IsZero () &&
            (now - m_lastConsumeTs) < MilliSeconds (m_idleQuietMs))
            {
            // Ještě je brzo – posuň kontrolu dál
            m_idleApplyEv = Simulator::Schedule (
                MilliSeconds (m_idleQuietMs),
                &SBuffer::OnIdleQuiet,
                this);
            return;
            }

        // 2) Pokud není v bufferu nic, nemá smysl s prahem hýbat
        if (m_currentKeyBit == 0)
            {
            m_quietBumpArmed = false;
            return;
            }

        // 3) Dolní mez prahu: použijeme SMinimal (= m_minKeyBit)
        //    Pokud chceš nechat doběhnout až do nuly, změň na: const uint32_t minThr = 0;
        const uint32_t minThr = m_minKeyBit;

        if (m_thresholdKeyBit <= minThr)
            {
            // Jsme už na spodní mezi – dál nesnižujeme
            m_quietBumpArmed = false;
            return;
            }

        // 4) Spočti krok dolů; pokud QuietBumpStep==0, spadneme na 1000 bitů
        const uint32_t keySizeBits = std::max<uint32_t> (m_defaultKeySize, 512u);
        uint32_t step = (m_quietBumpStep != 0) ? m_quietBumpStep : 1000u;

        uint32_t target;
        if (m_thresholdKeyBit > step)
            {
            target = m_thresholdKeyBit - step;
            }
        else
            {
            target = minThr;
            }

        if (target < minThr)
            {
            target = minThr;
            }

        // zarovnání na násobek velikosti klíče
        target -= (target % keySizeBits);

        // pokud po zarovnání nevznikla reálná změna, skonči
        if (target >= m_thresholdKeyBit)
            {
            m_quietBumpArmed = false;
            return;
            }

        // 5) Reálně snížíme práh
        NS_LOG_INFO ("[SBuffer::OnIdleQuiet] LOWER thr "
                    << m_thresholdKeyBit << " -> " << target
                    << " (level=" << m_currentKeyBit << ")");

        m_thresholdKeyBit = target;
        EmitThresholdTrace ();   // ať se to propsuje do grafu (fialová čára)

        //////////6.1.26//////////////////////
        m_thresholdKeyBitChangeTrace(m_thresholdKeyBit);
        m_currentKeyBitChangeTrace(m_currentKeyBit);
        //////////////////////////////////////


        // >>> NOVÉ – přepočítej stav a zapiš řádek do stats_* logu
        CheckState();
        AppendStatsRow();
        // <<< KONEC NOVÉHO

        m_quietBumpArmed = false;
    }


    ///////////////////////////////////////
    void SBuffer::StartSAdaptive()
    {
        if (m_sAdaptEvent.IsRunning()) m_sAdaptEvent.Cancel();
        // první průchod okamžitě, další po 1 s (můžeš si přidat atribut Time, tady je jednoduchá verze)
        m_sAdaptEvent = Simulator::Schedule(Seconds(0.05), &SBuffer::SAdaptiveTick, this);

    }


    void SBuffer::StopSAdaptive()
    {
        if (m_sAdaptEvent.IsRunning()) m_sAdaptEvent.Cancel();
    }

    void SBuffer::SAdaptiveTick()
    {
        const uint32_t ks    = std::max<uint32_t>(m_defaultKeySize, 512u);
        const uint32_t base  = m_sThresholdBase;

        //////////////
        //const uint32_t cap   = (m_sMaxThresholdCap != 0) ? std::min(m_sMaxThresholdCap, m_maxKeyBit) : m_maxKeyBit;
        uint32_t cap = m_maxKeyBit;
        if (m_sMaxThresholdCap != 0) cap = std::min(cap, m_sMaxThresholdCap);
        if (m_sMmaxPrint != 0)       cap = std::min(cap, m_sMmaxPrint);
        //////////////

        const uint32_t span  = (cap > base) ? (cap - base) : (base / 2u);
        const uint32_t thr   = m_thresholdKeyBit;
        const uint32_t level = m_currentKeyBit;

        if (span < ks) { // nic k adaptaci
            m_sAdaptEvent = Simulator::Schedule(Seconds(1.0), &SBuffer::SAdaptiveTick, this);
            return;
        }

        // --- KAI (0..1) a EWMA trend na Δlevel ---
        const double kai = std::clamp( (double)((int64_t)level - (int64_t)base) / (double)std::max<uint32_t>(1u, span),
                                    0.0, 1.0 );

        const double delta = (m_prevLevel < 0) ? 0.0 : (double)((int64_t)level - m_prevLevel);
        m_prevLevel = level;
        m_sEwma = m_sEwmaAlpha * delta + (1.0 - m_sEwmaAlpha) * m_sEwma;

        const bool down = (m_sEwma < 0.0);   // spotřeba převažuje
        const bool up   = (m_sEwma > 0.0);   // doplňování převažuje

        if (down) { m_trendDownCnt++; m_trendUpCnt = 0; }
        else if (up) { m_trendUpCnt++; m_trendDownCnt = 0; }
        else { m_trendUpCnt = m_trendDownCnt = 0; }

        const uint32_t headroom = (level > thr) ? (level - thr) : 0u;

        uint32_t newThr = thr;

        // --- zvednout práh: málo rezerv (kai <= Low) + trvalý pokles + malý headroom ---
        if (m_trendDownCnt >= m_sTrendN && kai <= m_sKaiLow && headroom < (m_sGuardZoneBits + ks) && thr < cap) {
            newThr = std::min<uint32_t>( cap, thr + m_sAdaptStepBits );
        }

        // --- snížit práh: hodně rezerv (kai >= High) + trvalý růst + velký headroom ---
        if (m_trendUpCnt >= m_sTrendN && kai >= m_sKaiHigh && headroom > (2u * m_sGuardZoneBits) && thr > base) {
            const uint32_t dec = std::min<uint32_t>( m_sAdaptStepBits, thr - base );
            newThr = thr - dec;
        }

        // zarovnání a aplikace
        if (newThr != thr) 
        {
            //SetMthr(newThr);   // volá QBuffer::SetMthr() a zároveň vytriggeruje trace do grafu
            /*
            newThr -= (newThr % ks);
            if (newThr != m_thresholdKeyBit) {
                m_thresholdKeyBit = newThr;
                EmitThresholdTrace(); // vykreslí posun fialové čáry

                 // >>> NOVÉ – přepočítej stav podle NOVÉHO prahu
                CheckState();
                AppendStatsRow();
                // <<< KONEC NOVÉHO


                // reset trendu, ať se krok po kroku neposouváme příliš rychle
                m_trendUpCnt = m_trendDownCnt = 0;
            }*/

            ////////////////////////////
            SetMthr(newThr);   // triggerne trace + stats (a má SBuffer clamp přes dynamic_cast)
            CheckState();      // <<< TO JE KLÍČ: nový thr má tlačit na CHARGING/WARNING

            // reset trendu, ať to necuká moc rychle
            m_trendUpCnt = 0;
            m_trendDownCnt = 0;

            /////////////////6.1.26/////////////
            m_kai = kai;                 // kai je tvá lokální hodnota
            m_emaBufferDelta = m_sEwma;  // lokální EWMA

            m_kaiChangeTrace(m_kai);
            m_ewmaDeltaChangeTrace(m_emaBufferDelta);
            /////////////////////////////////////
        }

        std::cout << "[SAdapt] t=" << Simulator::Now().GetSeconds()
            << " level=" << m_currentKeyBit
            << " thr=" << m_thresholdKeyBit
            << " base=" << m_sThresholdBase
            << " cap="  << ((m_sMaxThresholdCap != 0) ? std::min(m_sMaxThresholdCap, m_maxKeyBit) : m_maxKeyBit)
            << " ewma=" << m_sEwma
            << " up="   << m_trendUpCnt
            << " down=" << m_trendDownCnt << std::endl;



        // další tick (1 s – můžeš udělat atribut pro periodu)
        m_sAdaptEvent = Simulator::Schedule(Seconds(1.0), &SBuffer::SAdaptiveTick, this);
    }

    void
    SBuffer::ApplyPolicyToBase ()
    {
        // Zarovnání na velikost klíče (aby kroky vyšly v násobcích key size)
        const uint32_t ks = std::max<uint32_t> (m_defaultKeySize, 512u);

        // Profily:
        //  - BASELINE   = AES (jemné pohyby, velký klid)
        //  - AGGRESSIVE = OTP (rychlé reakce, velké kroky)
        //  - CONSERVATIVE = hodně vyhlazené
        double   alpha;       // EWMA α
        double   kaiLow;
        double   kaiHigh;
        uint32_t quietMs;     // pro quiet-bump
        double   stepScale;   // násobek kroku m_sAdaptStepBits
        double   guardScale;  // násobek m_sGuardZoneBits

        switch (m_policy)
        {
            case AGGRESSIVE:
                // „Demonstrační“ agresivní profil, aby byl rozdíl dobře vidět
                alpha      = 0.55;   // mnohem citlivější na aktuální změnu
                kaiLow     = 0.50;   // při poklesu pod 50 % span už chceme zvedat thr
                kaiHigh    = 0.95;   // snížení thr jen při skoro plném bufferu
                quietMs    = 4000;   // klid pro quiet-bump, pokud ho máš zapnutý
                stepScale  = 2.5;    // velké kroky prahu
                guardScale = 1.8;    // větší guard zóna -> bezpečnější minimum
                m_enableQuietBump = false; // ať ti to thr zase nesráží dolů
                break;


            case CONSERVATIVE:
                // hodně hladké – spíš pro test stability
                alpha      = 0.15;
                kaiLow     = 0.15;
                kaiHigh    = 0.85;
                quietMs    = 15000;  // 15 s bez spotřeby
                stepScale  = 0.5;    // menší kroky
                guardScale = 1.5;    // větší headroom nad prahem
                break;

            case BASELINE:
            default:
                // AES-friendly profil
                alpha      = 0.25;
                kaiLow     = 0.25;
                kaiHigh    = 0.75;
                quietMs    = 8000;   // 8 s bez spotřeby
                stepScale  = 1.0;
                guardScale = 1.0;
                break;
        }

        // 1) KAI+EWMA parametry
        m_sEwmaAlpha = alpha;
        m_sKaiLow    = kaiLow;
        m_sKaiHigh   = kaiHigh;

        // 2) Quiet-bump – přepíšeme timeout podle politiky
        m_idleQuietMs = quietMs;
        m_sQuietMs    = quietMs;

        // 3) Přeškáluj krok adaptace (pokud už byl spočten v DoInitialize)
        if (m_sAdaptStepBits != 0)
        {
            m_sAdaptStepBits = static_cast<uint32_t> (std::round (stepScale * double (m_sAdaptStepBits)));
            if (m_sAdaptStepBits < ks) m_sAdaptStepBits = ks;
            m_sAdaptStepBits -= (m_sAdaptStepBits % ks);
        }

        // 4) Přeškáluj guard zónu
        if (m_sGuardZoneBits != 0)
        {
            m_sGuardZoneBits = static_cast<uint32_t> (std::round (guardScale * double (m_sGuardZoneBits)));
            if (m_sGuardZoneBits < ks) m_sGuardZoneBits = ks;
            m_sGuardZoneBits -= (m_sGuardZoneBits % ks);
        }

        std::cout << "SBuffer::ApplyPolicyToBase policy=" << int (m_policy)
                    << " alpha="   << m_sEwmaAlpha
                    << " kaiLow="  << m_sKaiLow
                    << " kaiHigh=" << m_sKaiHigh
                    << " quietMs=" << m_idleQuietMs
                    << " step="    << m_sAdaptStepBits
                    << " guard="   << m_sGuardZoneBits << std::endl;
    }

   

    SBuffer::SBuffer(SBuffer::Type type, uint32_t size)
    {
        NS_LOG_FUNCTION(this << size);
        SetKeySize(size);
        SetType(type);
        if(type == STREAM_SBUFFER) //Must be able to store keys
            Configure(
                0,
                500000000,
                500000000,
                0,
                size
            );
        m_notReadyKeyCount = 0;
        m_notReadyBitCount = 0;
        m_currentStreamIndex = 0;
        m_relayActive = false;
    }


    SBuffer::~SBuffer()
    {
        NS_LOG_FUNCTION (this);
        m_keys.clear();
        m_stream_keys.clear();
        m_supply_keys.clear();
    }

    void
    SBuffer::SetType(SBuffer::Type type)
    {
        NS_LOG_FUNCTION(this);
        m_type = type;
    }

    SBuffer::Type
    SBuffer::GetType()
    {
        NS_LOG_FUNCTION(this);
        return m_type;
    }
 

    uint32_t
    SBuffer::GetDefaultKeyCount(uint32_t number)
    {
        NS_LOG_FUNCTION(this << number); 
        uint32_t keyCount {0}; 

        for(auto it = m_keys.begin(); it != m_keys.end(); ++it)
        {   
            /*
            NS_LOG_FUNCTION(this
                << "\nKey ID:\t" << it->second->GetId()
                << "\nKey State:\t" << it->second->GetState()
                << "\nKey Size:\t" << it->second->GetSizeInBits()
                << "\nGetKeySize():\t" << GetKeySize()
            );
            */

            if(it->second->GetSizeInBits() == GetKeySize() && it->second->GetState() == QKDKey::READY)
                keyCount++;

            if(number && keyCount == number)
                break;
        }

        NS_LOG_FUNCTION(this << number << keyCount << m_keys.size());
        return keyCount;
    }

    uint32_t
    SBuffer::GetSKeyCount()
    {
        NS_LOG_FUNCTION(this << GetKeyCount() << m_notReadyKeyCount);
        //Note 'state' is cosidered READY. We are requesting number of keys in READY state
        if(GetKeyCount() > m_notReadyKeyCount) 
            return GetKeyCount() - m_notReadyKeyCount;
        return 0;
    }

    uint32_t
    SBuffer::GetSBitCount()
    {
        NS_LOG_FUNCTION(this << GetBitCount() << m_notReadyBitCount);
        //Note 'state' is cosidered READY. We are requesting amount of key in READY state
        if(GetBitCount() > m_notReadyBitCount) 
            return GetBitCount() - m_notReadyBitCount;
        return GetBitCount();
    }


    bool
    SBuffer::StoreKey(Ptr<QKDKey> key, bool fireTraces)
    {
        NS_LOG_FUNCTION(this
            << "\nKey ID:\t" << key->GetId()
            << "\nKey Size:\t" << key->GetSizeInBits()
            << "\nKey State:\t" << key->GetStateString()
            << "\nKey Value:\t" << key->ToString()
            << "\nGetBitCount():\t" << GetBitCount()
            << "\nfireTraces:\t" << fireTraces
        );
        //Sbuffer should never fire traces in Qbuffer! 
        bool output = QBuffer::StoreKey(key, false); 
        if(output && key->GetState() == QKDKey::READY && fireTraces)
        {
            LogUpdate(key->GetSizeInBits(), true);
        }
        return output; 
    }


    std::string
    SBuffer::StatsKindToken() const
    {
        return "S";
    }

    std::string
    SBuffer::StatsFileStem() const
    {
        // token “S” drží stejné pojmenování výstupů jako stock
        return "S";
    }



    void
    SBuffer::LogUpdate(uint32_t diffValue, bool positive)
    {
        NS_LOG_FUNCTION(this << m_currentKeyBit << diffValue << positive);

        ////////////////
        StatsTick_AccumulateNow();   // stejné jako v QBuffer::LogUpdate


        if(positive)
        {
            m_currentKeyBit += diffValue;
            m_currentKeyBitChangeTrace(m_currentKeyBit); 
            m_bitsUsedInTimePeriod += diffValue;
        }else{

            if(diffValue > m_currentKeyBit)
                diffValue = 0;

            m_currentKeyBit -= diffValue;
            m_currentKeyBitChangeTrace(m_currentKeyBit); 
            m_bitsUsedInTimePeriod -= diffValue;

            // >>> NOVÉ – nahlásit spotřebu pro „quiet bump“
            // pouze pro LOCAL_SBUFFER a jen když se opravdu něco odečetlo

            //1.12
            
            if (diffValue > 0 && m_type == LOCAL_SBUFFER)
            {
                NoteConsumption(diffValue);
            }
            
            // <<< KONEC NOVÉHO KÓDU
        }

        // 3) Doplň statistiky – to v SBufferu chybělo
        if (m_stats.enabled)
        {
            if (positive)
            {
                m_stats.bitsAdded += diffValue;
                m_eval.bitsAdded  += diffValue;   // pro řádek „summary_*“
            }
            else
            {
                m_stats.bitsRemoved += diffValue;
                m_eval.bitsRemoved  += diffValue; // pro řádek „summary_*“
            }
        }
        /////////////////////


         std::cout << Simulator::Now().GetSeconds()
              << " SBuffer - LOGUPDATE[" << GetRemoteNodeId()
              << "] " << (positive ? "+" : "-")
              << diffValue << " bits, current=" << m_currentKeyBit
              << std::endl;

        NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit); 
        uint32_t sbitcount = GetSBitCount(); 
        NS_LOG_FUNCTION(this << "GetSBitCount(): " << sbitcount);
        //NS_ASSERT(m_currentKeyBit == sbitcount);

        uint32_t keycount = GetKeyCount(); 
        NS_LOG_FUNCTION(this << "keyCount: " << keycount);
        uint32_t keySize = GetKeySize();
        NS_LOG_FUNCTION(this << "keySize: " << keySize); 
        //NS_ASSERT(m_currentKeyBit == keycount* keySize);


        ///////////////////////////////// TEMP TEMP TEMP /////////////////////////////////
        // Collect all keys in READY state
        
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


        NS_LOG_FUNCTION(this << "m_stream_keys.size(): " << m_stream_keys.size());  
        for (auto it = m_stream_keys.begin(); it != m_stream_keys.end(); ++it) {
            if (it->second->GetState() == QKDKey::READY) { 
                totalReadyKeyCount += it->second->GetSizeInBits();
                NS_LOG_FUNCTION(this << "id:" << it->second->GetId() << "\t size:" << it->second->GetSizeInBits());
            }
        }
        NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit);
        NS_LOG_FUNCTION(this << "totalReadyKeyCount: " << totalReadyKeyCount);


        NS_LOG_FUNCTION(this << "m_supply_keys.size(): " << m_supply_keys.size());  
        for (auto it = m_supply_keys.begin(); it != m_supply_keys.end(); ++it) {
            if (it->second->GetState() == QKDKey::READY) { 
                totalReadyKeyCount += it->second->GetSizeInBits();
                NS_LOG_FUNCTION(this << "id:" << it->second->GetId() << "\t size:" << it->second->GetSizeInBits());
            }
        }
        NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit);
        NS_LOG_FUNCTION(this << "totalReadyKeyCount: " << totalReadyKeyCount);
 
        NS_ASSERT(totalReadyKeyCount == m_currentKeyBit);
        
        ///////////////////////////////// TEMP TEMP TEMP /////////////////////////////////


        CheckState();

        // 5) Zapiš okamžitý řádek do „stats_*“ (časová řada)
        AppendStatsRow();                     // zděděno z QBufferu

    }

    Ptr<QKDKey>
    SBuffer::GetTransformCandidate(uint32_t size)
    {
        NS_LOG_FUNCTION(this << size );
        NS_LOG_FUNCTION(this << GetSBitCount());

        std::cout<<Simulator::Now().GetSeconds()
                  << " SBuffer::GetTransformCandidate " << std::endl;

        //return random key from s-buffer(key must be READY)
        if(size == 0)
        { 
            uint32_t keyCount = GetKeyCount(); 
            NS_LOG_FUNCTION(this << "keyCount: " << keyCount);
            if (!keyCount) {
                NS_LOG_DEBUG("Not enough keys in SBuffer to select a transform candidate");
                return nullptr;
            }

            // Collect all keys in READY state
            NS_LOG_FUNCTION(this << "m_keys.size(): " << m_keys.size()); 
            uint32_t totalReadyKeyCount = 0;
            std::vector<decltype(m_keys)::iterator> readyKeys;
            for (auto it = m_keys.begin(); it != m_keys.end(); ++it) {
                if (it->second->GetState() == QKDKey::READY) {
                    readyKeys.push_back(it);
                    totalReadyKeyCount += it->second->GetSizeInBits();
                    NS_LOG_FUNCTION(this << "id:" << it->second->GetId() << "\t size:" << it->second->GetSizeInBits());
                }
            }

            NS_LOG_FUNCTION(this << "totalReadyKeyCount: " << totalReadyKeyCount);
            NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit);
            NS_ASSERT(totalReadyKeyCount == m_currentKeyBit);


            if (readyKeys.empty()) {
                NS_LOG_DEBUG("No READY keys available in SBuffer!");
                // Alternatively:
                return nullptr;
            }

            // Pick random READY key
            auto chosenIt = readyKeys[std::rand() % readyKeys.size()]; 
            NS_LOG_FUNCTION(this << "get a key " << chosenIt->second->GetId() << " of size " << chosenIt->second->GetSizeInBits() );

            return GetKey(chosenIt->second->GetId());

        } else {

            Ptr<QKDKey> optimalKey = nullptr;         // Smallest ready key ≥ size
            Ptr<QKDKey> largestReadyKey = nullptr;    // Largest ready key

            NS_LOG_FUNCTION(this << "m_keys.size(): " << m_keys.size()); 
            uint32_t totalReadyKeyCount = 0;
            std::vector<decltype(m_keys)::iterator> readyKeys;
            for (auto it = m_keys.begin(); it != m_keys.end(); ++it) {
                if (it->second->GetState() == QKDKey::READY) {
                    readyKeys.push_back(it);
                    totalReadyKeyCount += it->second->GetSizeInBits();
                    NS_LOG_FUNCTION(this << "id:" << it->second->GetId() << "\t size:" << it->second->GetSizeInBits());
                }
            }
            NS_LOG_FUNCTION(this << "totalReadyKeyCount: " << totalReadyKeyCount);
            NS_LOG_FUNCTION(this << "m_currentKeyBit: " << m_currentKeyBit);
            NS_ASSERT(totalReadyKeyCount == m_currentKeyBit);


            for (const auto& [id, key] : m_keys) 
            {
                if (key->GetState() != QKDKey::READY)
                    continue;

                // Track largest ready key
                if (!largestReadyKey || key->GetSizeInBits() > largestReadyKey->GetSizeInBits())
                    largestReadyKey = key;

                // Track smallest ready key ≥ size
                if (key->GetSizeInBits() >= size) {
                    if (!optimalKey || key->GetSizeInBits() < optimalKey->GetSizeInBits())
                        optimalKey = key;
                }
            }

            if (!optimalKey && !largestReadyKey) {
                return nullptr;
            }
 
            if(!optimalKey)
            {   
                NS_LOG_FUNCTION(this << "largestReadyKey size: " <<  largestReadyKey->GetSizeInBits() );

                NS_ASSERT(largestReadyKey);
                return GetKey(largestReadyKey->GetId()); //This will remove key from s-buffer and fire traces
            }

            if(optimalKey->GetSizeInBits() == size)
            {
                NS_LOG_FUNCTION(this << "optimalKey size: " <<  largestReadyKey->GetSizeInBits() );
                return GetKey(optimalKey->GetId()); //This will remove key from s-buffer and fire traces
            }

            NS_LOG_FUNCTION(this << ">>>>>>>>>>>>>>>>>>>>");
            LogUpdate(0, true);
            NS_LOG_FUNCTION(this << "<<<<<<<<<<<<<<<<<<<<");

            NS_LOG_FUNCTION(this << "optimalKey keyId: " <<  optimalKey->GetId() << " of size " << optimalKey->GetSizeInBits() << " bits");
            //Optimal key in this case is not removed, its value is updated and it is marked as INIT
            std::string keyId = optimalKey->GetId();
            std::string value = optimalKey->GetKeyString();
            std::string rKeyValue = value.substr(0, size/8);

            uint32_t oldKeySizeInBits = optimalKey->GetSizeInBits();
            NS_LOG_FUNCTION(this << "oldKeySizeInBits1: " << oldKeySizeInBits);
            value.erase(0, size/8);
 
            Ptr<QKDKey> key = CreateObject<QKDKey>(keyId, rKeyValue);
            key->SwitchToState(QKDKey::INIT);

            auto it = m_keys.find(optimalKey->GetId());     //Find the key in s-buffer
            it->second->SetValue(value);                    //Set the key value
            NS_LOG_FUNCTION(this << key->GetId() << " of size " << key->GetSizeInBits()<< " bits is reduced to size " << key->GetSizeInBits() << " bits");

            oldKeySizeInBits -= key->GetSizeInBits();
            NS_LOG_FUNCTION(this << "oldKeySizeInBits2: " << oldKeySizeInBits); 

            NS_LOG_FUNCTION(this << "Update graphs to include details about key reduction!");
            LogUpdate(key->GetSizeInBits(), false); 
             
            MarkKey(optimalKey->GetId(), QKDKey::INIT);

            return key;
        }
    }

    Ptr<QKDKey>
    SBuffer::GetHalfKey (std::string keyId, uint32_t size)
    {
    NS_LOG_FUNCTION (this << keyId << size);
    std::cout << Simulator::Now ().GetSeconds ()
                << " SBuffer::GetHalfKey" << " id=" << keyId
                << " reqSize=" << size << std::endl;

    auto it = m_keys.find (keyId);

    // 1) Klíč v SBufferu vůbec není
    if (it == m_keys.end ())
    {
        std::cout << this << " GetHalfKey: key " << keyId
                << " was not found in SBuffer, returning NULL" << std::endl;
        NS_LOG_WARN (this << " GetHalfKey: key " << keyId
                        << " was not found in SBuffer, returning NULL");
        return nullptr;
    }

    uint32_t keyBits = it->second->GetSizeInBits ();

    // 2) Klíč je menší než požadovaná velikost – nedává smysl řezat
    if (keyBits < size)
    {
        std::cout << this << " GetHalfKey: requested " << size
                << " bits but key " << keyId << " has only "
                << keyBits << " bits, returning NULL" << std::endl;
        NS_LOG_WARN (this << " GetHalfKey: requested " << size
                        << " bits but key " << keyId << " has only "
                        << keyBits << " bits, returning NULL");
        return nullptr;
    }

    // 3) Klíč je přesně velikosti size – použijeme standardní GetKey()
    if (keyBits == size)
    {
        std::cout << this << " GetHalfKey: key " << keyId
                << " has exact size " << keyBits
                << " bits, using GetKey()" << std::endl;
        return GetKey (keyId);  // tahle funkce klíč smaže z bufferu a zaloguje
    }

    // 4) Klíč je větší než size – "řízneme" a část vrátíme
    NS_LOG_FUNCTION (this << "oldKeySizeInBits1: " << keyBits);

    std::string value  = it->second->GetKeyString ();
    std::string rValue = value.substr (0, size / 8);
    value.erase (0, size / 8);

    Ptr<QKDKey> key = CreateObject<QKDKey> (keyId, rValue);

    NS_LOG_FUNCTION (this << " created half-key " << key->GetId ()
                            << " size " << key->GetSizeInBits () << " bits");

    // zbytek uložíme zpět do původního klíče
    it->second->SetValue (value);

    // update grafů o spotřebovaných bitech
    LogUpdate (key->GetSizeInBits (), false);

    std::cout << this << " GetHalfKey: key " << keyId
                << " split: returned " << key->GetSizeInBits ()
                << " bits, remaining " << it->second->GetSizeInBits ()
                << " bits" << std::endl;

    return key;
    }

    /* //puvodni
    Ptr<QKDKey>
    SBuffer::GetHalfKey(std::string keyId, uint32_t size)
    {
        NS_LOG_FUNCTION(this << keyId << size);
        std::cout<<Simulator::Now().GetSeconds()
                  << " SBuffer::GetHalfKey " << std::endl;


        auto it = m_keys.find(keyId);
        if(it!=m_keys.end())
        {
            if(it->second->GetSizeInBits() > size)
            {
                uint32_t oldKeySizeInBits = it->second->GetSizeInBits();
                NS_LOG_FUNCTION(this << "oldKeySizeInBits1: " << oldKeySizeInBits);
                std::string value = it->second->GetKeyString();
                std::string rValue = value.substr(0, size/8);
                value.erase(0, size/8);
                NS_LOG_FUNCTION(this << value);

                Ptr<QKDKey> key = CreateObject<QKDKey>(keyId, rValue);
                NS_LOG_FUNCTION(this << key->GetId() << key->GetSizeInBits());
                it->second->SetValue(value);

                NS_LOG_FUNCTION(this << key->GetId() << " of size " << key->GetSizeInBits()<< " bits is reduced to size " << key->GetSizeInBits() << " bits"); 
                oldKeySizeInBits -= key->GetSizeInBits();
                NS_LOG_FUNCTION(this << "oldKeySizeInBits2: " << oldKeySizeInBits); 

                NS_LOG_FUNCTION(this << "Update graphs to include details about key reduction!");
                LogUpdate(key->GetSizeInBits(), false);

                //Key remains in READY state!
                return key;
            }else if(it->second->GetSizeInBits() == size){

                return GetKey(keyId);
            }
        }
        else
        {
            //NS_FATAL_ERROR(this << "Key " << keyId << " was not found!");
            ///pridano
            // MOD: místo pádu jen zaloguj a vrať nullptr
            std::cout << this << " GetHalfKey: key " << keyId
                            << " was not found in SBuffer, returning NULL" << std::endl;
            return nullptr;
        }

        return nullptr;
    }*/


    Ptr<QKDKey>
    SBuffer::GetKey(uint32_t size)
    {
        NS_LOG_FUNCTION(this << size);
        Ptr<QKDKey> key;
        //for(auto it : m_keys.begin())
        for(auto it = m_keys.begin(); it != m_keys.end(); ++it)
            if(it->second->GetSizeInBits() == size && it->second->GetState() == QKDKey::READY){
                key = GetKey(it->second->GetId()); //This will fire traces and remove the key!
                break;
            }

            std::cout<<Simulator::Now().GetSeconds()
                  << " SBuffer::GetKey " << std::endl;

        return key;
    }


    //NOTE: Function is allowed to return NULL value. Processing is left to the KM.
    Ptr<QKDKey>
    SBuffer::GetKey(std::string keyId, bool fireTraces)
    {
        Ptr<QKDKey> key = QBuffer::GetKey(keyId, false);
        if(key && key->GetState() == QKDKey::READY && fireTraces) 
            LogUpdate(key->GetSizeInBits(), false);

            std::cout<<Simulator::Now().GetSeconds()
                  << " SBuffer::GetKey " << std::endl;

        CheckState();
        return key; 
    }

    void
    SBuffer::StoreSupplyKey(Ptr<QKDKey> key)
    {
        NS_LOG_FUNCTION(this << key->GetId() << key->GetSizeInBits());

        if(GetType() == SBuffer::STREAM_SBUFFER)
        {
            NS_LOG_FUNCTION(this << "Store in m_stream_keys!");
            m_stream_keys.insert(std::make_pair(std::stoi(key->GetId()), key));
        } else { 
            NS_LOG_FUNCTION(this << "Store in m_supply_keys!");
            m_supply_keys.insert(std::make_pair(key->GetId(), key));
        }

        if(key->GetState() == QKDKey::READY)
            LogUpdate(key->GetSizeInBits(), true);
    }

    Ptr<QKDKey>
    SBuffer::GetSupplyKey(std::string keyId)
    {
        NS_LOG_FUNCTION(this << keyId);
        auto it = m_supply_keys.find(keyId);
        if(it != m_supply_keys.end()){
            Ptr<QKDKey> sKey = it->second;
            m_supply_keys.erase(it); //Remove Key
            if(sKey && sKey->GetState() == QKDKey::READY) {
                LogUpdate(sKey->GetSizeInBits(), false);
                CheckState();
            }
            return sKey;
        }else{
            NS_LOG_ERROR(this);
            return nullptr;
        }
    }

    Ptr<QKDKey>
    SBuffer::GetStreamKey()
    {
        NS_LOG_FUNCTION(this);
        auto it = m_stream_keys.begin();
        Ptr<QKDKey> streamKey {NULL};
        if(it != m_stream_keys.end())
        {// && it->second->GetSizeInBits() == GetKeySize())
            streamKey = it->second;
            NS_LOG_FUNCTION(this << it->second->GetId() << streamKey->GetSizeInBits() );
            m_stream_keys.erase(it);
            if(streamKey && streamKey->GetState() == QKDKey::READY) 
            {
                LogUpdate(streamKey->GetSizeInBits(), false);
                CheckState();
            }
        }else
            NS_LOG_ERROR(this << "No chunk key available!");

        return streamKey;
    }

    void
    SBuffer::InsertKeyToStreamSession(Ptr<QKDKey> key)
    {
         NS_LOG_FUNCTION(this
            << "\nKey ID:\t" << key->GetId()
            << "\nKey Size:\t" << key->GetSizeInBits()
            << "\nKey State:\t" << key->GetStateString()
            << "\nKey Value:\t" << key->ToString()
            << "\nGetBitCount():\t" << GetBitCount()
            << "\nm_currentStreamIndex:\t" << m_currentStreamIndex
        );

        //Take last stored index m_currentStreamIndex
        bool startingInReady {true};
        uint32_t startingIndex = m_currentStreamIndex;
        if(m_stream_keys.rbegin() != m_stream_keys.rend())
        {
            startingIndex = m_stream_keys.rbegin()->first;
            NS_LOG_FUNCTION(this << "\nLast key index:" << m_stream_keys.rbegin()->second->GetId()
                                 << "\nLast key value:" << m_stream_keys.rbegin()->second->GetKeyString()
                            );
            if(m_stream_keys.rbegin()->second->GetSizeInBits() != GetKeySize())
                startingInReady = false;
            else
                startingIndex++;
        }

        //NS_LOG_FUNCTION(this << "Chunk size(bytes), Start Index, Start Ready" << GetKeySize()/8 << startingIndex << startingInReady);
        //copy
        std::string keyValue = key->GetKeyString();
        while(!keyValue.empty())
        {
            if(!startingInReady)
            {     
                    NS_LOG_FUNCTION(this << "!startingInReady");
                    uint32_t diff = GetKeySize()/8 -(m_stream_keys.rbegin()->second)->GetSize(); //In bytes
                    //Check the size of the keyValue, is it enough to fill the diff
                    std::string incompleteChunkKey =(m_stream_keys.rbegin()->second)->GetKeyString();
                    if(keyValue.size() >= diff)
                    {   
                        std::string initKeyValue = keyValue;
                        std::string diffKey = keyValue.substr(0, diff);
                        std::string temp = keyValue.substr(diff);
                        keyValue = temp;
                        std::string completeKey = incompleteChunkKey + diffKey;
                        (m_stream_keys.rbegin()->second)->SetValue(completeKey); //Set the value of the key

                        NS_LOG_FUNCTION(this << "initKeyValue.size()" << initKeyValue.size() * 8);
                        NS_LOG_FUNCTION(this << "diffKey.size()" << diffKey.size() * 8);
                        NS_LOG_FUNCTION(this << "keyValue.size()" << keyValue.size() * 8 );
                        NS_LOG_FUNCTION(this << "incompleteChunkKey.size()" << incompleteChunkKey.size() * 8 );
                        NS_LOG_FUNCTION(this << "completeKey.size()" << completeKey.size() * 8);

                        if(key->GetState() == QKDKey::READY)
                            LogUpdate(diffKey.size() * 8, true);

                        startingIndex++;
                        startingInReady = true;
                    }else{
                        std::string completeKey = incompleteChunkKey + keyValue;
                        (m_stream_keys.rbegin()->second)->SetValue(completeKey); //Set the value of the key
                        LogUpdate(keyValue.size() * 8, true);
                        keyValue.clear();
                        startingIndex++; //Increase index
                    }

            }else{

                NS_LOG_FUNCTION(this << "startingInReady == TRUE");
                uint32_t len; //len is in bytes
                if(keyValue.size() >= GetKeySize()/8)
                len = GetKeySize()/8;
                else
                len = keyValue.size();

                std::string keyTemp {keyValue.substr(0, len)};
                std::string temp {keyValue.substr(len)};
                keyValue = temp;

                Ptr<QKDKey> tempKey = CreateObject<QKDKey>(std::to_string(startingIndex), keyTemp);
                StoreSupplyKey(tempKey);
                startingIndex++; //Increase index
            
            }
        }

        m_currentStreamIndex = startingIndex - 1;
        NS_LOG_FUNCTION( this << "Last index stored is " << m_currentStreamIndex );

    }

    uint32_t
    SBuffer::GetStreamKeyCount()
    {
        NS_LOG_FUNCTION(this << m_stream_keys.size());
        uint32_t streamKeyCount {0};
        if(!m_stream_keys.empty()){
            streamKeyCount = m_stream_keys.size();
            if( m_stream_keys.rbegin()->second->GetSizeInBits() != GetKeySize() )
                streamKeyCount--;
        }

        return streamKeyCount;
    }

    uint32_t
    SBuffer::GetStreamIndex()
    {
        NS_LOG_FUNCTION(this);
        return m_currentStreamIndex;
    }

    uint32_t
    SBuffer::GetNextIndex()
    {
        NS_LOG_FUNCTION(this);
        uint32_t nextIndex {0};
        if(!m_stream_keys.empty())
            nextIndex = m_stream_keys.begin()->first;

        return nextIndex;
    }


    /*
    void
    SBuffer::MarkKey(
        std::string keyId,
        QKDKey::QKDKeyState_e state
    )
    {
        NS_LOG_FUNCTION(this << keyId << state);

        auto it = m_keys.find(keyId);
        if(it != m_keys.end())
        {
            NS_LOG_FUNCTION(this << "we found the key with id " << keyId << " and it was in state: " << it->second->GetStateString());
            //Fire traces
            if(it->second->GetState() == QKDKey::READY && state != QKDKey::READY)
            {
                m_notReadyKeyCount++;
                m_notReadyBitCount += it->second->GetSizeInBits();
                it->second->SwitchToState(state);
                NS_LOG_FUNCTION(this << "1 Switching key with id " << keyId << " to NEW state: " << it->second->GetStateString());
                LogUpdate(it->second->GetSizeInBits(), false);
            }else if(it->second->GetState() != QKDKey::READY && state == QKDKey::READY){
                NS_LOG_FUNCTION(this << "2 previous" << m_notReadyBitCount << m_notReadyKeyCount << it->second->GetSizeInBits() << "to READY 0  ");
                if(m_notReadyBitCount < it->second->GetSizeInBits() || m_notReadyKeyCount == 0) NS_FATAL_ERROR(this << "to READY 0 - not ready");
                m_notReadyKeyCount--;
                m_notReadyBitCount -= it->second->GetSizeInBits();
                it->second->SwitchToState(state);
                NS_LOG_FUNCTION(this << "2 Switching key with id " << keyId << " to NEW state: " << it->second->GetStateString());
                LogUpdate(it->second->GetSizeInBits(), true);
            }else if(state == QKDKey::OBSOLETE){
                NS_LOG_FUNCTION(this << "3 previous" << m_notReadyBitCount << m_notReadyKeyCount << it->second->GetSizeInBits() << "to OBSOLETE 0 ");
                if(m_notReadyBitCount < it->second->GetSizeInBits() || m_notReadyKeyCount == 0) NS_FATAL_ERROR(this << "to OBSOLETE 0 - not ready");
                m_notReadyKeyCount--;
                m_notReadyBitCount -= it->second->GetSizeInBits();
                GetKey(keyId);
            }

            NS_LOG_FUNCTION(this << "m_notReadyKeyCount:" << m_notReadyKeyCount << m_notReadyBitCount);
            NS_LOG_FUNCTION(this << "m_notReadyBitCount:" << m_notReadyBitCount << m_notReadyBitCount);
        }else
            NS_FATAL_ERROR(this << "Key not found for marking!" << keyId << state);
    }*/

    void
    SBuffer::MarkKey (std::string keyId, QKDKey::QKDKeyState_e state)
    {
    NS_LOG_FUNCTION (this << keyId << state);

    auto it = m_keys.find (keyId);
    if (it == m_keys.end ())
        {
        // Dříve tu byl NS_FATAL_ERROR -> pád simulace
        std::cout << Simulator::Now ().GetSeconds ()
                    << " SBuffer::MarkKey: key " << keyId
                    << " not found in SBuffer, ignoring." << std::endl;
        NS_LOG_WARN (this << "MarkKey: key " << keyId
                            << " not found in SBuffer (probably already consumed) – skipping.");
        return;
        }

    QKDKey::QKDKeyState_e oldState = it->second->GetState ();
    uint32_t keyBits = it->second->GetSizeInBits ();

    NS_LOG_FUNCTION (this << "we found the key with id " << keyId
                            << " and it was in state: " << it->second->GetStateString ()
                            << ", new state=" << state);

    // READY -> jiný stav (NOT-READY)
    if (oldState == QKDKey::READY && state != QKDKey::READY)
        {
        m_notReadyKeyCount++;
        m_notReadyBitCount += keyBits;

        it->second->SwitchToState (state);
        NS_LOG_FUNCTION (this << "1 Switching key with id " << keyId
                                << " to NEW state: " << it->second->GetStateString ());
        // z READY do NOT-READY: odečteme ready bity z grafu
        LogUpdate (keyBits, false);
        }
    // NOT-READY -> READY
    else if (oldState != QKDKey::READY && state == QKDKey::READY)
        {
        NS_LOG_FUNCTION (this << "2 previous"
                                << " notReadyBits=" << m_notReadyBitCount
                                << " notReadyKeys=" << m_notReadyKeyCount
                                << " keyBits=" << keyBits << " to READY");

        if (m_notReadyBitCount < keyBits || m_notReadyKeyCount == 0)
            {
            // dříve NS_FATAL_ERROR – teď jen varování a nebudeme hýbat počítadly
            NS_LOG_WARN (this << "MarkKey to READY: inconsistent counters "
                                << "(notReadyBits=" << m_notReadyBitCount
                                << ", notReadyKeys=" << m_notReadyKeyCount
                                << ", keyBits=" << keyBits
                                << ") – switching state without updating counters.");
            it->second->SwitchToState (state);
            }
        else
            {
            m_notReadyKeyCount--;
            m_notReadyBitCount -= keyBits;

            it->second->SwitchToState (state);
            NS_LOG_FUNCTION (this << "2 Switching key with id " << keyId
                                    << " to NEW state: " << it->second->GetStateString ());
            // z NOT-READY do READY: přidáme ready bity do grafu
            LogUpdate (keyBits, true);
            }
        }
    // libovolný -> OBSOLETE (a klíč se odstraní z bufferu)
    else if (state == QKDKey::OBSOLETE)
        {
        NS_LOG_FUNCTION (this << "3 previous"
                                << " notReadyBits=" << m_notReadyBitCount
                                << " notReadyKeys=" << m_notReadyKeyCount
                                << " keyBits=" << keyBits << " to OBSOLETE");

        if (m_notReadyBitCount < keyBits || m_notReadyKeyCount == 0)
            {
            // dříve NS_FATAL_ERROR – teď jen upozornění
            NS_LOG_WARN (this << "MarkKey to OBSOLETE: inconsistent counters "
                                << "(notReadyBits=" << m_notReadyBitCount
                                << ", notReadyKeys=" << m_notReadyKeyCount
                                << ", keyBits=" << keyBits
                                << ") – removing key without updating counters.");
            // klíč stejně musíme odstranit, jen nebudeme upravovat notReady* počítadla
            GetKey (keyId);
            }
        else
            {
            m_notReadyKeyCount--;
            m_notReadyBitCount -= keyBits;

            // OBSOLETE -> fyzicky klíč vybereme z bufferu (původní chování)
            GetKey (keyId);
            }
        }
    else
        {
        // jiná změna stavu, která neovlivňuje počítadla READY / NOT-READY
        it->second->SwitchToState (state);
        }

    NS_LOG_FUNCTION (this << "m_notReadyKeyCount: " << m_notReadyKeyCount);
    NS_LOG_FUNCTION (this << "m_notReadyBitCount: " << m_notReadyBitCount);
    }


    void
    SBuffer::SetKeyLifetime(std::string keyId)
    {
        NS_LOG_FUNCTION(this);
    }

    void
    SBuffer::SetRelayState(bool relayActive)
    {
        NS_LOG_FUNCTION(this);
        m_relayActive = relayActive;
    }

    bool
    SBuffer::IsRelayActive()
    {
        NS_LOG_FUNCTION(this);
        return m_relayActive;
    }

} // namespace ns3
