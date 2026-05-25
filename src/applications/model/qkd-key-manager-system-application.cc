/*
 * Copyright(c) 2024 DOTFEESA www.tk.etf.unsa.ba
 * 
 *
 * Author:  Emir Dervisevic <emir.dervisevic@etf.unsa.ba>
 *          Miralem Mehic <miralem.mehic@ieee.org>
 */

#include "ns3/log.h"
#include "ns3/qcen-control.h"
#include "ns3/address.h"
#include "ns3/node.h"
#include "ns3/nstime.h"
#include "ns3/socket.h"
#include "ns3/simulator.h"
#include "ns3/tcp-socket-factory.h"
#include "ns3/packet.h"
#include "ns3/uinteger.h"
#include "ns3/trace-source-accessor.h"
#include "http.h"
#include "json.h"
#include <iostream>
#include <fstream>
#include <string>

#include "qkd-key-manager-system-application.h"

#include <filesystem>
#include <iomanip>
#include <limits>
#include <algorithm>
#include <map>
#include <vector>
#include <utility>

namespace ns3 {

static double
A20Clamp01(double v)
{
  if (v < 0.0)
  {
    return 0.0;
  }

  if (v > 1.0)
  {
    return 1.0;
  }

  return v;
}

///////////////////////////////////
static std::ofstream g_relayBorrowTrace;

static void
EnsureRelayBorrowTraceOpen()
{
  if (g_relayBorrowTrace.is_open())
  {
    return;
  }

  std::filesystem::create_directories("results");
  g_relayBorrowTrace.open("results/relay_borrow_trace.csv",
                          std::ios::out | std::ios::trunc);

  g_relayBorrowTrace
    << "timeSec;kmsNode;relayDstKmNodeId;nextHop;policy;"
    << "feederBitsBefore;encDemand;feederNeed;borrowBudgetBits;"
    << "allocatedBorrowBits;grantedBorrowBits;feederBitsAfter;"
    << "qLevelBefore;qLevelAfter;qThrBits;relayFloorBits;qBorrowWindowBits;"
    << "belowThrBeforeBits;belowThrAfterBits;reserveUsedBelowThrBits;"
    << "servedWhileBelowThrBits;remainingAboveFloorBits;nearFloorEventsCount\n";
}




static void
AppendRelayBorrowTrace(uint32_t kmsNode,
                       uint32_t relayDstKmNodeId,
                       uint32_t nextHop,
                       uint32_t policy,
                       uint32_t feederBitsBefore,
                       uint32_t encDemand,
                       uint32_t feederNeed,
                       uint32_t borrowBudgetBits,
                       uint32_t allocatedBorrowBits,
                       uint32_t grantedBorrowBits,
                       uint32_t feederBitsAfter,
                       uint32_t qLevelBefore,
                       uint32_t qLevelAfter,
                       uint32_t qThrBits,
                       uint32_t relayFloorBits,
                       uint32_t qBorrowWindowBits,
                       uint32_t belowThrBeforeBits,
                       uint32_t belowThrAfterBits,
                       uint32_t reserveUsedBelowThrBits,
                       uint32_t servedWhileBelowThrBits,
                       uint32_t remainingAboveFloorBits,
                       uint32_t nearFloorEventsCount)
{
  EnsureRelayBorrowTraceOpen();

  g_relayBorrowTrace << std::fixed << std::setprecision(6)
                   << Simulator::Now().GetSeconds() << ';'
                   << kmsNode << ';'
                   << relayDstKmNodeId << ';'
                   << nextHop << ';'
                   << policy << ';'
                   << feederBitsBefore << ';'
                   << encDemand << ';'
                   << feederNeed << ';'
                   << borrowBudgetBits << ';'
                   << allocatedBorrowBits << ';'
                   << grantedBorrowBits << ';'
                   << feederBitsAfter << ';'
                   << qLevelBefore << ';'
                   << qLevelAfter << ';'
                   << qThrBits << ';'
                   << relayFloorBits << ';'
                   << qBorrowWindowBits << ';'
                   << belowThrBeforeBits << ';'
                   << belowThrAfterBits << ';'
                   << reserveUsedBelowThrBits << ';'
                   << servedWhileBelowThrBits << ';'
                   << remainingAboveFloorBits << ';'
                   << nearFloorEventsCount
                   << '\n';

  g_relayBorrowTrace.flush();
}



static Ptr<ns3::QKDKeyManagerSystemApplication>
FindKmsAppOnNode(uint32_t nodeId)
{
  Ptr<Node> node = NodeList::GetNode(nodeId);
  if (!node)
  {
    return nullptr;
  }

  for (uint32_t i = 0; i < node->GetNApplications(); ++i)
  {
    Ptr<QKDKeyManagerSystemApplication> kms =
        node->GetApplication(i)->GetObject<QKDKeyManagerSystemApplication>();
    if (kms)
    {
      return kms;
    }
  }

  return nullptr;
}
/////////////////////////////

NS_LOG_COMPONENT_DEFINE("QKDKeyManagerSystemApplication");

NS_OBJECT_ENSURE_REGISTERED(QKDKeyManagerSystemApplication);

TypeId
QKDKeyManagerSystemApplication::GetTypeId()
{
  static TypeId tid = TypeId("ns3::QKDKeyManagerSystemApplication")
    .SetParent<Application>()
    .SetGroupName("Applications")
    .AddConstructor<QKDKeyManagerSystemApplication>()
    .AddAttribute("Protocol", "The type of protocol to use.",
                   TypeIdValue(TcpSocketFactory::GetTypeId()),
                   MakeTypeIdAccessor(&QKDKeyManagerSystemApplication::m_tid),
                   MakeTypeIdChecker())
    .AddAttribute("LocalAddress", "The ipv4 address of the application",
                   Ipv4AddressValue(),
                   MakeIpv4AddressAccessor(&QKDKeyManagerSystemApplication::m_local),
                   MakeIpv4AddressChecker())
    .AddAttribute("MaximalKeysPerRequest",
                   "The maximal number of keys per request(ESTI QKD 014)",
                   UintegerValue(20),
                   MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_maxKeyPerRequest),
                   MakeUintegerChecker<uint32_t>())
    .AddAttribute("MinimalKeySize",
                   "The minimal size of key QKDApp can request",
                   UintegerValue(32), //in bits
                   MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_minKeySize),
                   MakeUintegerChecker<uint32_t>())
    .AddAttribute("MaximalKeySize",
                   "The maximal size of key QKDApp can request",
                   UintegerValue(10240), //in bits
                   MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_maxKeySize),
                   MakeUintegerChecker<uint32_t>())  
    .AddAttribute("BufferList", "The list of Qbuffers needed for plotting QKDGraphs.",
                   ObjectVectorValue(),
                   MakeObjectVectorAccessor(&QKDKeyManagerSystemApplication::m_qbuffersVector),
                   MakeObjectVectorChecker<QKDGraph>()) 

    .AddTraceSource("Tx", "A new packet is created and is sent to the APP",
                   MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_txTrace),
                   "ns3::QKDKeyManagerSystemApplication::Tx")
    .AddTraceSource("Rx", "A packet from the APP has been received",
                   MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_rxTrace),
                   "ns3::QKDKeyManagerSystemApplication::Rx")
    .AddTraceSource("TxKMSs", "A new packet is created and is sent to the APP",
                   MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_txTraceKMSs),
                   "ns3::QKDKeyManagerSystemApplication::TxKMSs")
    .AddTraceSource("RxKMSs", "A packet from the APP has been received",
                   MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_rxTraceKMSs),
                   "ns3::QKDKeyManagerSystemApplication::RxKMSs")
    .AddTraceSource("QKDKeyGenerated", "The trace to monitor key material received from QL",
                     MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_qkdKeyGeneratedTrace),
                     "ns3::QKDKeyManagerSystemApplication::QKDKeyGenerated")
    .AddTraceSource("KeyServed", "The trece to monitor key usage",
                     MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_keyServedTrace),
                     "ns3::QKDKeyManagerSystemApplication::KeyServed")
    .AddTraceSource("KeyConsumedLink", "The trece to monitor p2p key usage",
                     MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_keyConsumedLink),
                     "ns3::QKDKeyManagerSystemApplication::KeyConsumedLink")
    .AddTraceSource("RelayConsumption", "The trace to monitor key material consumed for key relay",
                     MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_keyConsumedRelay),
                     "ns3::QKDKeyManagerSystemApplication::RelayConsumption")
    /*.AddTraceSource("WasteRelay", "The trace to monitor failed relays",
                     MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_keyWasteRelay),
                     "ns3::QKDKeyManagerSystemApplication::WasteRelay")*/
                     /////////////////
    .AddTraceSource("WasteRelay", "The trace to monitor failed relays",
                 MakeTraceSourceAccessor(&QKDKeyManagerSystemApplication::m_keyWasteRelay),
                 "ns3::QKDKeyManagerSystemApplication::WasteRelay")

    .AddAttribute("EnableRelayAwareFill",
               "If true, RELAY_SBUFFER deficit may proactively refill feeder LOCAL_SBUFFER(nextHop, enc).",
               BooleanValue(false),
               MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayAwareFill),
               MakeBooleanChecker())
               ///////////////

    .AddAttribute("EnableMultiDownstreamSelection",
                  "If true, among RELAY_SBUFFERs sharing the same feeder nextHop, only the largest-deficit candidate is served.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableMultiDownstreamSelection),
                  MakeBooleanChecker())

    .AddAttribute("EnableRelayRandomSelection",
              "If true, guarded relay borrowing selects one random eligible downstream relay branch.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayRandomSelection),
              MakeBooleanChecker())

    .AddAttribute("EnableRelayBorrowOnlyBelowThreshold",
                  "If true, guarded relay borrowing is allowed only when feeder QBuffer level is at or below its threshold.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayBorrowOnlyBelowThreshold),
                  MakeBooleanChecker())

    .AddAttribute("EnableRelayWinnerLease",
              "If true, after a successful guarded relay borrow a short feeder-local lease is granted to the selected relay flow.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayWinnerLease),
              MakeBooleanChecker())

    .AddAttribute("RelayWinnerLeaseSec",
                  "Duration of the local feeder winner lease after successful guarded borrow.",
                  DoubleValue(0.10),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayWinnerLeaseSec),
                  MakeDoubleChecker<double>(0.0))

        .AddAttribute("EnablePeriodicRelayWinnerOverlay",
                  "If true, keep baseline behavior and only periodically select one relay winner that may use protected below-threshold borrowing.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enablePeriodicRelayWinnerOverlay),
                  MakeBooleanChecker())

    .AddAttribute("PeriodicRelayWinnerPeriodSec",
                  "Period for recomputing the overlay relay winner on each feeder nextHop.",
                  DoubleValue(10.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_periodicRelayWinnerPeriodSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("EnablePeriodicRelayBorrowTicket",
                  "If true, arm at most one feeder-local relay borrow ticket per period. Only the ticket winner may borrow below threshold once.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enablePeriodicRelayBorrowTicket),
                  MakeBooleanChecker())

    .AddAttribute("PeriodicRelayBorrowTicketPeriodSec",
                  "Period for issuing one feeder-local relay borrow ticket.",
                  DoubleValue(10.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_periodicRelayBorrowTicketPeriodSec),
                  MakeDoubleChecker<double>(0.0))

        .AddAttribute("EnableRelayContentionEpoch",
                  "If true, feeder-local relay winner selection is enabled only during contention epochs near threshold.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayContentionEpoch),
                  MakeBooleanChecker())

    .AddAttribute("RelayContentionEnterBandBits",
                  "Enter contention epoch when qLevel <= qThr + this band and at least two relay contenders share the feeder.",
                  UintegerValue(10240),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayContentionEnterBandBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RelayContentionExitBandBits",
                  "Exit contention epoch when qLevel >= qThr + this band or feeder contention disappears.",
                  UintegerValue(20480),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayContentionExitBandBits),
                  MakeUintegerChecker<uint32_t>())


    .AddAttribute("EnableRelayFixedWinnerDebug",
              "If true, guarded borrow below threshold is allowed only for one fixed relay destination.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayFixedWinnerDebug),
              MakeBooleanChecker())

.AddAttribute("RelayFixedWinnerDst",
              "Fixed relay destination allowed to borrow below threshold when debug winner mode is enabled. 0 disables the mode.",
              UintegerValue(0),
              MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayFixedWinnerDst),
              MakeUintegerChecker<uint32_t>())
              
  .AddAttribute("RelayBorrowTriggerBandBits",
              "Additional A20 trigger band above qThr for guarded relay borrowing. 0 means automatic: 3 * RelayBorrowBatchCapBits, aligned to key size.",
              UintegerValue(0),
              MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayBorrowTriggerBandBits),
              MakeUintegerChecker<uint32_t>())

        

    .AddAttribute("RelayBorrowRearmBandBits",
                  "Additional rearm band above qThr required before another guarded relay pulse is allowed. 0 means encDemand.",
                  UintegerValue(0),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayBorrowRearmBandBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RelaySinglePulseCapBits",
                  "Maximum number of bits granted by one guarded relay pulse. 0 means encDemand.",
                  UintegerValue(0),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relaySinglePulseCapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RelayEmergencyStreakMin",
              "Minimum number of consecutive relay emergency checks before one-shot below-threshold rescue is allowed.",
              UintegerValue(2),
              MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayEmergencyStreakMin),
              MakeUintegerChecker<uint32_t>(1))

    .AddAttribute("EnableRelayPreventivePreposition",
              "If true, fixed-winner relay flow may request one preventive above-threshold pre-position pulse in warning band above protected headroom.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayPreventivePreposition),
              MakeBooleanChecker())

    .AddAttribute("RelayPrepositionBandBits",
              "Width of the preventive warning band above protected headroom. 0 means one pulse width.",
              UintegerValue(0),
              MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayPrepositionBandBits),
              MakeUintegerChecker<uint32_t>())

    .AddAttribute("EnableRelayFairness",
              "If true, add starvation bonus to relay branch selection so long-unserved branches gain priority.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayFairness),
              MakeBooleanChecker())

    .AddAttribute("RelayStarvationBonusBitsPerSec",
                  "Bonus bits per second added to relay selection score when a branch was not assisted.",
                  UintegerValue(1024),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayStarvationBonusBitsPerSec),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RelayStarvationBonusCapBits",
                  "Maximum starvation bonus added to relay branch selection score.",
                  UintegerValue(16384),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayStarvationBonusCapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("EnableRelayDistanceBias",
                  "If true, relay winner selection adds an explicit distance-aware bonus using relayPriority as distance/service proxy.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayDistanceBias),
                  MakeBooleanChecker())

        .AddAttribute("EnableRelayPriorityBias",
                  "If true, relay winner selection adds an explicit administrator-defined priority bonus.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayPriorityBias),
                  MakeBooleanChecker())

    .AddAttribute("RelayPriorityBiasFrac",
                  "Fraction of relay deficit multiplied by normalized administrator priority and added as priority bonus.",
                  DoubleValue(0.25),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayPriorityBiasFrac),
                  MakeDoubleChecker<double>(0.0, 4.0))

    .AddAttribute("RelayPriorityBonusCapBits",
                  "Maximum administrator-priority bonus added to relay selection score.",
                  UintegerValue(16384),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayPriorityBonusCapBits),
                  MakeUintegerChecker<uint32_t>())

        .AddAttribute("EnableRelayRateAwareBaseScore",
                  "If true, relay winner base score is computed as a hybrid of normalized relay deficit and normalized offered-rate pressure.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayRateAwareBaseScore),
                  MakeBooleanChecker())

    .AddAttribute("RelayBaseDeficitWeightFrac",
                  "Weight of normalized relay deficit in the hybrid relay base score.",
                  DoubleValue(0.65),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayBaseDeficitWeightFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayBaseRateWeightFrac",
                  "Weight of normalized offered-rate pressure in the hybrid relay base score.",
                  DoubleValue(0.35),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayBaseRateWeightFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))
    

    .AddAttribute("RelayDistanceBiasFrac",
                  "Fraction of relay deficit multiplied by normalized distance/priority and added as distance-aware bonus.",
                  DoubleValue(0.75),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayDistanceBiasFrac),
                  MakeDoubleChecker<double>(0.0, 4.0))

    .AddAttribute("RelayDistanceBonusCapBits",
                  "Maximum distance-aware bonus added to relay selection score.",
                  UintegerValue(32768),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayDistanceBonusCapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("EnableRelayScoreDebugLog",
                  "If true, logs full relay winner score decomposition for each contender.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayScoreDebugLog),
                  MakeBooleanChecker())

        .AddAttribute("EnableSourceWinnerRecommendation",
                  "If true, relay arbitration first checks source-driven winner recommendation before local fallback selection.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableSourceWinnerRecommendation),
                  MakeBooleanChecker())

    .AddAttribute("EnableSourceWinnerCoordinator",
                  "If true, this KMS periodically computes and sends source-driven relay winner recommendations.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableSourceWinnerCoordinator),
                  MakeBooleanChecker())

    .AddAttribute("SourceWinnerStrictMode",
                  "If true, valid source winner recommendation is used as strict feeder owner during contention epoch whenever locally eligible.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_sourceWinnerStrictMode),
                  MakeBooleanChecker())

    .AddAttribute("EnableSourceWinnerDebugLog",
                  "If true, logs source-driven winner recommendation compute/store/forward actions.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableSourceWinnerDebugLog),
                  MakeBooleanChecker())

    .AddAttribute("SourceWinnerPeriodSec",
                  "Period for source winner recommendation recomputation on coordinator KMS.",
                  DoubleValue(10.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceWinnerPeriodSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("SourceWinnerValiditySec",
                  "Validity horizon of one source winner recommendation.",
                  DoubleValue(12.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceWinnerValiditySec),
                  MakeDoubleChecker<double>(0.0))

        .AddAttribute("EnableSourceNeedScore",
                  "If true, source-driven winner selection uses normalized NeedScore instead of the older rate/priority/hop-only score.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableSourceNeedScore),
                  MakeBooleanChecker())

    .AddAttribute("EnableSourcePathFeedbackFactor",
                  "If true, source NeedScore is multiplied by cached path feasibility learned from previous A20 ACKs.",
                  BooleanValue(true),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableSourcePathFeedbackFactor),
                  MakeBooleanChecker())

    .AddAttribute("EnableSourcePathFeasibilityProbe",
                  "If true, source winner selection first probes top-k candidate paths and nominates only a currently feasible bounded-assistance path.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableSourcePathFeasibilityProbe),
                  MakeBooleanChecker())

    .AddAttribute("SourceProbeTopK",
                  "Number of top NeedScore candidates probed before final source winner nomination.",
                  UintegerValue(2),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_sourceProbeTopK),
                  MakeUintegerChecker<uint32_t>(1))

    .AddAttribute("SourceProbeWaitSec",
                  "Delay between sending lightweight path feasibility probes and finalizing the source winner.",
                  DoubleValue(0.05),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceProbeWaitSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("SourceProbeRequiredFeasibilityFrac",
                  "Minimum feasible/requested ratio required for a probed path to be considered safe.",
                  DoubleValue(1.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceProbeRequiredFeasibilityFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("SourceProbeTtlSec",
                  "Validity horizon for one outstanding lightweight source path probe.",
                  DoubleValue(2.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceProbeTtlSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("SourceNeedDeficitWeight",
                  "Weight of normalized RELAY S-buffer deficit in source NeedScore.",
                  DoubleValue(0.50),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedDeficitWeight),
                  MakeDoubleChecker<double>(0.0, 10.0))

    .AddAttribute("SourceNeedRateWeight",
                  "Weight of normalized offered traffic rate in source NeedScore.",
                  DoubleValue(0.10),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedRateWeight),
                  MakeDoubleChecker<double>(0.0, 10.0))

    .AddAttribute("SourceNeedHopWeight",
                  "Weight of normalized path hop distance in source NeedScore.",
                  DoubleValue(0.25),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedHopWeight),
                  MakeDoubleChecker<double>(0.0, 10.0))

    .AddAttribute("SourceNeedPriorityWeight",
                  "Weight of normalized administrative priority in source NeedScore.",
                  DoubleValue(0.10),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedPriorityWeight),
                  MakeDoubleChecker<double>(0.0, 10.0))

    .AddAttribute("SourceNeedStarvationWeight",
                  "Weight of starvation age in source NeedScore.",
                  DoubleValue(0.10),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedStarvationWeight),
                  MakeDoubleChecker<double>(0.0, 10.0))

    .AddAttribute("SourceNeedRecentHelpPenaltyWeight",
                  "Penalty weight for recently helped relay destinations in source NeedScore.",
                  DoubleValue(0.15),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedRecentHelpPenaltyWeight),
                  MakeDoubleChecker<double>(0.0, 10.0))

    .AddAttribute("SourceNeedStarvationWindowSec",
                  "Window used to normalize starvation age in source NeedScore.",
                  DoubleValue(30.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedStarvationWindowSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("SourceNeedRecentHelpWindowSec",
                  "Window used to normalize recent-help penalty in source NeedScore.",
                  DoubleValue(30.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourceNeedRecentHelpWindowSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("SourcePathFeedbackFloor",
                  "Minimum path feasibility factor used after partial/failed A20 feedback to avoid permanent starvation.",
                  DoubleValue(0.25),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourcePathFeedbackFloor),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("SourcePathFeedbackTtlSec",
                  "Validity time of cached A20 path feasibility feedback.",
                  DoubleValue(60.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_sourcePathFeedbackTtlSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("RelayRecentHelpPenaltyFrac",
              "Fraction of current relay selection score temporarily subtracted when the branch was helped very recently. 0 disables cooldown-aware compensation.",
              DoubleValue(0.0),
              MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayRecentHelpPenaltyFrac),
              MakeDoubleChecker<double>(0.0, 1.0))
    
        .AddAttribute("EnableRelayFlowDebt",
                  "If true, each KMS accumulates local starvation debt for relay flows that remain deficit-heavy.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayFlowDebt),
                  MakeBooleanChecker())

    .AddAttribute("RelayFlowDebtGainFrac",
                  "Fraction of current relay deficit added to local flow debt on each relay-check event.",
                  DoubleValue(0.25),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayFlowDebtGainFrac),
                  MakeDoubleChecker<double>(0.0, 2.0))

    .AddAttribute("RelayFlowDebtWeightFrac",
                  "Weight of local flow debt when added into relay selection score.",
                  DoubleValue(0.50),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayFlowDebtWeightFrac),
                  MakeDoubleChecker<double>(0.0, 2.0))

    .AddAttribute("RelayFlowDebtCapBits",
                  "Maximum local starvation debt per relay destination.",
                  UintegerValue(131072),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayFlowDebtCapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("EnableRelayUrgencyExchange",
                  "If true, downstream KMS piggybacks relay urgency back upstream in RELAY responses.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayUrgencyExchange),
                  MakeBooleanChecker())

    .AddAttribute("RemoteRelayUrgencyWeightFrac",
                  "Weight of downstream remote urgency when added into relay selection score.",
                  DoubleValue(0.50),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_remoteRelayUrgencyWeightFrac),
                  MakeDoubleChecker<double>(0.0, 2.0))

    .AddAttribute("RemoteRelayUrgencyCapBits",
                  "Maximum remote urgency value stored per relay destination.",
                  UintegerValue(131072),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_remoteRelayUrgencyCapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RemoteRelayUrgencyTtlSec",
                  "Validity time of remote urgency learned from downstream RELAY responses.",
                  DoubleValue(2.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_remoteRelayUrgencyTtlSec),
                  MakeDoubleChecker<double>(0.0))
    //////////
    .AddAttribute("RelayBorrowPolicy",
              "A5.2 relay borrow policy: 0=EQ, 1=RATE, 2=PRIO, 3=HYB.",
              UintegerValue(0),
              MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayBorrowPolicyRaw),
              MakeUintegerChecker<uint32_t>(0, 3))

    .AddAttribute("RelayBorrowBudgetFrac",
                  "Fraction of relay borrow window [relay floor .. Mthr] allowed in one guarded relay-feed action.",
                  DoubleValue(0.50),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayBorrowBudgetFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayBorrowBatchCapBits",
                  "Absolute cap for one guarded relay-feed action; 0 means one key.",
                  UintegerValue(10240),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayBorrowBatchCapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RelayHybridRateWeight",
                  "HYB policy weight for normalized offered rate.",
                  DoubleValue(0.50),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayHybridRateWeight),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayHybridPriorityWeight",
                  "HYB policy weight for normalized application priority.",
                  DoubleValue(0.50),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayHybridPriorityWeight),
                  MakeDoubleChecker<double>(0.0, 1.0))


    .AddAttribute("RelayPriorityTieBreakerOnly",
              "If true, priority is used only as a small tie-breaker on top of rate-driven HYB.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_relayPriorityTieBreakerOnly),
              MakeBooleanChecker())

    .AddAttribute("RelayPriorityTieBreakWeight",
                  "Small extra weight for priority when RelayPriorityTieBreakerOnly=true.",
                  DoubleValue(0.05),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayPriorityTieBreakWeight),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("EnableDominantFlowGuard",
                  "If true, non-dominant relay branches cannot consume the whole guarded borrow budget.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableDominantFlowGuard),
                  MakeBooleanChecker())

    .AddAttribute("RelayDominantGuardFrac",
                  "Fraction of guarded relay borrow budget effectively reserved for the dominant branch sharing the same feeder.",
                  DoubleValue(0.70),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayDominantGuardFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayBorrowCooldownSec",
                  "Minimum cooldown between two successful guarded borrow assists for the same relay destination.",
                  DoubleValue(10.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayBorrowCooldownSec),
                  MakeDoubleChecker<double>(0.0))
        .AddAttribute("EnableAsymmetryTrigger",
                  "If true, guarded relay borrowing is allowed only when the target relay branch is significantly worse than sibling branches on the same feeder.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableAsymmetryTrigger),
                  MakeBooleanChecker())

    .AddAttribute("RelayAsymmetryMinDeficitFrac",
                  "Minimum normalized relay deficit required to allow guarded borrowing.",
                  DoubleValue(0.30),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayAsymmetryMinDeficitFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayAsymmetryMinRatio",
                  "Minimum ratio between target deficit and strongest sibling deficit to allow borrowing.",
                  DoubleValue(1.25),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayAsymmetryMinRatio),
                  MakeDoubleChecker<double>(1.0))

    .AddAttribute("RelayAsymmetryMinGapBits",
                  "Minimum absolute deficit gap in bits to allow borrowing; 0 means auto = 2*keySize.",
                  UintegerValue(0),
                  MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_relayAsymmetryMinGapBits),
                  MakeUintegerChecker<uint32_t>())

    .AddAttribute("RelayRecentBorrowWindowSec",
                  "Window length for measuring recent guarded borrow dominance.",
                  DoubleValue(1.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayRecentBorrowWindowSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("RelayRecentBorrowShareCap",
                  "If one relay branch already consumed more than this share of recent guarded borrow on a feeder, dominant-flow guard penalizes it.",
                  DoubleValue(0.60),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayRecentBorrowShareCap),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayDominantPenaltyFrac",
                  "Score multiplier applied to an already-dominant relay branch.",
                  DoubleValue(0.20),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayDominantPenaltyFrac),
                  MakeDoubleChecker<double>(0.0, 1.0))

    .AddAttribute("RelayFeederBorrowCooldownSec",
                  "Minimum cooldown between two successful guarded borrow assists using the same feeder nextHop.",
                  DoubleValue(10.00),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_relayFeederBorrowCooldownSec),
                  MakeDoubleChecker<double>(0.0))

    .AddAttribute("EnableA12SecondaryRelayShare",
              "If true, non-winner relay branches may receive a small controlled share from the protected feeder reserve.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableA12SecondaryRelayShare),
              MakeBooleanChecker())

.AddAttribute("A12SecondaryShareBatchBits",
              "Maximum batch for one controlled secondary share to a non-winner relay flow.",
              UintegerValue(4096),
              MakeUintegerAccessor(&QKDKeyManagerSystemApplication::m_a12SecondaryShareBatchBits),
              MakeUintegerChecker<uint32_t>())

.AddAttribute("A12SecondaryShareCooldownSec",
              "Minimum cooldown between two controlled secondary shares on the same feeder.",
              DoubleValue(10.0),
              MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_a12SecondaryShareCooldownSec),
              MakeDoubleChecker<double>(0.0))

.AddAttribute("EnableEmergencyPulseBorrow",
              "If true, fixed-winner one-shot under-threshold emergency pulse is enabled.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableEmergencyPulseBorrow),
              MakeBooleanChecker())

///P2
     .AddAttribute("EnableP2SharedDstInstrumentation",
                  "If true, KMS observes and logs multiple applications sharing the same relay destination.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableP2SharedDstInstrumentation),
                  MakeBooleanChecker())

    .AddAttribute("EnableP2SoftArbitration",
                  "If true, shared-dst application requests are gated by local P2 soft score-based arbitration.",
                  BooleanValue(false),
                  MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableP2SoftArbitration),
                  MakeBooleanChecker())

    .AddAttribute("P2AgeWeight",
                  "Weight of waiting time in local P2 shared-dst application score.",
                  DoubleValue(0.35),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_p2AgeWeight),
                  MakeDoubleChecker<double>(0.0, 1000.0))

    .AddAttribute("P2ServedBitsPenaltyWeight",
                  "Penalty weight of already served bits in local P2 shared-dst application score.",
                  DoubleValue(0.60),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_p2ServedBitsPenaltyWeight),
                  MakeDoubleChecker<double>(0.0, 1000.0))

    .AddAttribute("P2ServedRequestsPenaltyWeight",
                  "Penalty weight of already served requests in local P2 shared-dst application score.",
                  DoubleValue(0.80),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_p2ServedRequestsPenaltyWeight),
                  MakeDoubleChecker<double>(0.0, 1000.0))

    .AddAttribute("P2SwitchMargin",
                  "Minimal score margin required before delaying the current shared-dst application.",
                  DoubleValue(0.10),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_p2SwitchMargin),
                  MakeDoubleChecker<double>(0.0, 1000.0))

    .AddAttribute("P2PriorityWeight",
                  "Additive priority bonus in local shared-dst P2 application score.",
                  DoubleValue(0.0),
                  MakeDoubleAccessor(&QKDKeyManagerSystemApplication::m_p2PriorityWeight),
                  MakeDoubleChecker<double>(0.0, 1000.0))

    .AddAttribute("EnableRelayPathTargetPropagation",
              "If true, the first successful owner-assist commit for a relay destination arms a shared target pulse size; downstream hops for the same relay destination may borrow at most this same amount during the cooldown window.",
              BooleanValue(false),
              MakeBooleanAccessor(&QKDKeyManagerSystemApplication::m_enableRelayPathTargetPropagation),
              MakeBooleanChecker())

;

  ;
  return tid;
}

QKDKeyManagerSystemApplication::QKDKeyManagerSystemApplication()
{
  NS_LOG_FUNCTION(this);
  m_totalRx = 0;
  m_kms_key_id = 0;
  m_encryptor = Create<QKDEncryptor>(64); //64 bits long key IDs. Collisions->0
  m_queueLogic = CreateObject<QKDKMSQueueLogic>();

  m_relayWinnerUniformRv = CreateObject<UniformRandomVariable>();

}

void
QKDKeyManagerSystemApplication::NoteP2AppSeen(uint32_t relayDstKmNodeId,
                                              const std::string& appId)
{
  if (relayDstKmNodeId == 0 || appId.empty())
  {
    return;
  }

  m_p2ObservedAppsByRelayDst[relayDstKmNodeId].insert(appId);
}

void
QKDKeyManagerSystemApplication::NoteP2AppServed(uint32_t relayDstKmNodeId,
                                                const std::string& appId,
                                                uint32_t servedBits)
{
  if (relayDstKmNodeId == 0 || appId.empty() || servedBits == 0)
  {
    return;
  }

  m_p2ServedBitsByRelayDstApp[relayDstKmNodeId][appId] += servedBits;
  m_p2ServedRequestsByRelayDstApp[relayDstKmNodeId][appId] += 1;
  m_p2LastServeSecByRelayDstApp[relayDstKmNodeId][appId] = Simulator::Now().GetSeconds();
}

uint32_t
QKDKeyManagerSystemApplication::GetP2ObservedAppCount(uint32_t relayDstKmNodeId) const
{
  auto it = m_p2ObservedAppsByRelayDst.find(relayDstKmNodeId);
  if (it == m_p2ObservedAppsByRelayDst.end())
  {
    return 0;
  }

  return static_cast<uint32_t>(it->second.size());
}


double
QKDKeyManagerSystemApplication::ComputeP2AppScore(uint32_t relayDstKmNodeId,
                                                  const std::string& appId,
                                                  double nowSec) const
{
  if (relayDstKmNodeId == 0 || appId.empty())
  {
    return 0.0;
  }

  // Age term: applications that waited longer get higher score.
  double ageSec = nowSec;

  auto lastOuterIt = m_p2LastServeSecByRelayDstApp.find(relayDstKmNodeId);
  if (lastOuterIt != m_p2LastServeSecByRelayDstApp.end())
  {
    auto lastIt = lastOuterIt->second.find(appId);
    if (lastIt != lastOuterIt->second.end())
    {
      ageSec = nowSec - lastIt->second;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }
  }

  // Served-bits penalty: applications already served a lot get lower score.
  uint64_t servedBits = 0ull;
  auto bitsOuterIt = m_p2ServedBitsByRelayDstApp.find(relayDstKmNodeId);
  if (bitsOuterIt != m_p2ServedBitsByRelayDstApp.end())
  {
    auto bitsIt = bitsOuterIt->second.find(appId);
    if (bitsIt != bitsOuterIt->second.end())
    {
      servedBits = bitsIt->second;
    }
  }

  // Served-requests penalty: applications served many times should also
  // gradually lose score, even if batches are similar in size.
  uint64_t servedRequests = 0ull;
  auto reqOuterIt = m_p2ServedRequestsByRelayDstApp.find(relayDstKmNodeId);
  if (reqOuterIt != m_p2ServedRequestsByRelayDstApp.end())
  {
    auto reqIt = reqOuterIt->second.find(appId);
    if (reqIt != reqOuterIt->second.end())
    {
      servedRequests = reqIt->second;
    }
  }

  // Normalize penalties to keep score scale stable.
  const double servedBitsPenalty =
      m_p2ServedBitsPenaltyWeight *
      (static_cast<double>(servedBits) / 512.0);

  const double servedRequestsPenalty =
      m_p2ServedRequestsPenaltyWeight *
      static_cast<double>(servedRequests);

  double priorityBonus = 0.0;

  auto prioOuterIt = m_p2PriorityByRelayDstApp.find(relayDstKmNodeId);
  if (prioOuterIt != m_p2PriorityByRelayDstApp.end())
  {
    auto prioIt = prioOuterIt->second.find(appId);
    if (prioIt != prioOuterIt->second.end())
    {
      double myPrio = static_cast<double>(std::max<uint32_t>(1u, prioIt->second));
      double maxPrio = myPrio;

      for (const auto& kv : prioOuterIt->second)
      {
        maxPrio = std::max(maxPrio,
                           static_cast<double>(std::max<uint32_t>(1u, kv.second)));
      }

      const double prioNorm = myPrio / std::max(1.0, maxPrio);
      priorityBonus = m_p2PriorityWeight * prioNorm;
    }
  }

  const double score =
      m_p2AgeWeight * ageSec
      - servedBitsPenalty
      - servedRequestsPenalty
      + priorityBonus;

  return score;
}

bool
QKDKeyManagerSystemApplication::ShouldDelayP2App(uint32_t relayDstKmNodeId,
                                                 const std::string& appId,
                                                 double nowSec) const
{
  if (!m_enableP2SoftArbitration ||
      relayDstKmNodeId == 0 ||
      appId.empty())
  {
    return false;
  }

  auto obsIt = m_p2ObservedAppsByRelayDst.find(relayDstKmNodeId);
  if (obsIt == m_p2ObservedAppsByRelayDst.end() || obsIt->second.size() <= 1)
  {
    return false;
  }

  const double myScore =
      ComputeP2AppScore(relayDstKmNodeId, appId, nowSec);

  double bestOtherScore = -1e18;
  bool hasOther = false;

  for (const auto& otherAppId : obsIt->second)
  {
    if (otherAppId == appId)
    {
      continue;
    }

    hasOther = true;
    const double otherScore =
        ComputeP2AppScore(relayDstKmNodeId, otherAppId, nowSec);

    if (otherScore > bestOtherScore)
    {
      bestOtherScore = otherScore;
    }
  }

  if (!hasOther)
  {
    return false;
  }

  // Delay current app only if another observed app has a clearly higher score.
  // Use stronger relative margin when myScore is positive; otherwise fall back to a stronger absolute margin.
  if (myScore > 0.0)
  {
    return (bestOtherScore > myScore * (1.0 + 3.0 * m_p2SwitchMargin));
  }

  return (bestOtherScore > myScore + 2.0 * m_p2SwitchMargin);
}



QKDKeyManagerSystemApplication::~QKDKeyManagerSystemApplication()
{
  NS_LOG_FUNCTION(this);
}


uint32_t
QKDKeyManagerSystemApplication::GetTotalRx() const
{
  NS_LOG_FUNCTION(this);
  return m_totalRx;
}

std::string
QKDKeyManagerSystemApplication::GetAddressString(Ipv4Address address)
{
  NS_LOG_FUNCTION(this);
  std::ostringstream srcKmsAddressTemp;
  address.Print(srcKmsAddressTemp); //IPv4Address to string
  return srcKmsAddressTemp.str();
}

void
QKDKeyManagerSystemApplication::SetController(Ptr<QKDControl> controller)
{
  NS_LOG_FUNCTION(this);
  m_controller = controller;
  GetController()->AssignKeyManager( GetNode() );
}

void
QKDKeyManagerSystemApplication::SetCenController(Ptr<QCenController> controller)
{
  NS_LOG_FUNCTION(this);
  m_cen_controller = controller;
}

Ptr<QCenController>
QKDKeyManagerSystemApplication::GetCenController()
{
  NS_LOG_FUNCTION(this);
  return m_cen_controller;
}
Ptr<QCenController>
QKDKeyManagerSystemApplication::GetCenController() const
{
  NS_LOG_FUNCTION(this);
  return m_cen_controller;
}

void
QKDKeyManagerSystemApplication::UpdateLinkState(uint32_t dstKmNodeId) //Should always be for point-to-point links! Is it enough to check on fill?(do not cosider state of S-Buffer)
{
  NS_LOG_FUNCTION(this << GetNode()->GetId() << dstKmNodeId);
  if(!GetCenController())
  {
    NS_LOG_FUNCTION(this << "Do nothing since centralized controller is not set!");
    return; //Do nothing since centralized controller is not set!
  } 

  Ptr<QBuffer> qBuffer {GetQBuffer(dstKmNodeId)};
  NS_ASSERT(qBuffer);

  Ptr<SBuffer> sBuffer {GetSBuffer(dstKmNodeId, "enc")};
  NS_ASSERT(sBuffer);

  auto it = m_link_states.find(dstKmNodeId);
  if(it == m_link_states.end()) NS_FATAL_ERROR(this << "Link not found!");
  if(it->second != 3 && qBuffer->GetState() == 3){// && sBuffer->GetSBitCount() < sBuffer->GetMthr()){
    NS_LOG_FUNCTION(this << "Link going down.");
    std::cout << "\nLink going DOWN: " << GetNode()->GetId() << "--" << dstKmNodeId << "at time -- " << Simulator::Now() << std::endl;
    GetCenController()->LinkDown(GetNode()->GetId(),dstKmNodeId);
    it->second = 3;
  }else if(it->second == 3 && qBuffer->GetBitCount() > qBuffer->GetMthr() && sBuffer->GetSBitCount() > sBuffer->GetMthr()){//qBuffer->GetState() != 3){// && sBuffer->GetSBitCount() > sBuffer->GetMthr()){
    NS_LOG_FUNCTION(this << "Link going up.");
    std::cout << "\nLink going UP: " << GetNode()->GetId() << "--" << dstKmNodeId << "at time -- " << Simulator::Now() << std::endl;
    GetCenController()->LinkUp(GetNode()->GetId(),dstKmNodeId);
    it->second = 0;
  }

}

///
/*
void
QKDKeyManagerSystemApplication::SendRelayAssistRequest(uint32_t nextHop,
                                                       uint32_t relayDstKmNodeId,
                                                       uint32_t requestedBits)
{
  NS_LOG_FUNCTION(this << nextHop << relayDstKmNodeId << requestedBits);

  Ipv4Address peerAddress = GetPeerKmAddress(nextHop);

  nlohmann::json payload;
  payload["source_node_id"] = GetNode()->GetId();
  payload["relay_flow_id"]  = relayDstKmNodeId;
  payload["requested_bits"] = requestedBits;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_assist";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type   = RELAY_ASSIST;
  query.peerNodeId    = nextHop;
  query.relay_flow_id = relayDstKmNodeId;
  query.requested_bits = requestedBits;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  NS_LOG_UNCOND("[A11-OWNER-ASSIST-REQ] kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDst=" << relayDstKmNodeId
                << " requestedBits=" << requestedBits);
}*/

void
QKDKeyManagerSystemApplication::SendRelayAssistRequest(uint32_t nextHop,
                                                       uint32_t relayDstKmNodeId,
                                                       uint32_t requestedBits,
                                                       bool preposition)
{
  NS_LOG_FUNCTION(this << nextHop << relayDstKmNodeId << requestedBits << preposition);

  // A20 strict send-side guard:
  // In message-based path-borrow mode, an emergency RELAY_ASSIST must belong
  // to an active local A20 transaction and must target exactly its downstream hop.
  // Otherwise stale/legacy assist requests can still reach the peer and consume
  // provider-side QBuffer material.
  if (m_enableRelayPathTargetPropagation &&
      !preposition &&
      relayDstKmNodeId != 0)
  {
    bool validA20Assist = false;

    auto txIt = m_relayPathTxnByDst.find(relayDstKmNodeId);
    if (txIt != m_relayPathTxnByDst.end())
    {
      const double nowSec = Simulator::Now().GetSeconds();
      const RelayPathTxnState& tx = txIt->second;

      validA20Assist =
          tx.active &&
          tx.waitingAck &&
          tx.txId != 0 &&
          nowSec <= tx.validUntilSec &&
          tx.downstreamKmNodeId == nextHop &&
          PeekRelayPathTicketRemainingBits(relayDstKmNodeId) > 0;
    }

    if (!validA20Assist)
    {
      NS_LOG_UNCOND("[A20-RELAY-ASSIST-SEND-BLOCK] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << relayDstKmNodeId
                    << " requestedBits=" << requestedBits
                    << " reason=no_valid_active_a20_path_txn_or_ticket");

      return;
    }
  }

  Ipv4Address peerAddress = GetPeerKmAddress(nextHop);

  const uint32_t propagatedRemainingBits =
      (m_enableRelayPathTargetPropagation
         ? PeekRelayPathTicketRemainingBits(relayDstKmNodeId)
         : 0u);

  uint32_t effectiveRequestedBits = requestedBits;

  // A20 hard send cap:
  // Never send a path-borrow assist request larger than the remaining local
  // path ticket or the configured batch cap.
  if (m_enableRelayPathTargetPropagation &&
      !preposition &&
      relayDstKmNodeId != 0)
  {
    if (propagatedRemainingBits > 0)
    {
      effectiveRequestedBits = std::min(effectiveRequestedBits, propagatedRemainingBits);
    }

    if (m_relayBorrowBatchCapBits > 0)
    {
      effectiveRequestedBits = std::min(effectiveRequestedBits, m_relayBorrowBatchCapBits);
    }
  }

  nlohmann::json payload;
  payload["source_node_id"] = GetNode()->GetId();
  payload["relay_flow_id"]  = relayDstKmNodeId;
  payload["requested_bits"] = effectiveRequestedBits;
  payload["assist_mode"]    = preposition ? "preposition" : "emergency";

  if (propagatedRemainingBits > 0)
  {
    payload["propagated_remaining_bits"] = std::min(propagatedRemainingBits,
                                                    effectiveRequestedBits);
  }

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_assist";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type    = RELAY_ASSIST;
  query.peerNodeId     = nextHop;
  query.relay_flow_id  = relayDstKmNodeId;
    query.requested_bits = effectiveRequestedBits;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  if (preposition)
  {
    NS_LOG_UNCOND("[A15-PREPOSITION-REQ] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " requestedBits=" << effectiveRequestedBits
                  << " propagatedRemainingBits=" << propagatedRemainingBits);
  }
  else
  {
    NS_LOG_UNCOND("[A11-OWNER-ASSIST-REQ] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " requestedBits=" << effectiveRequestedBits
                  << " propagatedRemainingBits=" << propagatedRemainingBits);
  }
}

void
QKDKeyManagerSystemApplication::ProcessRelayAssistRequest(HTTPMessage headerIn, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << headerIn.GetUri());

  nlohmann::json payload;
  try
  {
    payload = nlohmann::json::parse(headerIn.GetMessageBodyString());
  }
  catch(...)
  {
    NS_FATAL_ERROR(this << "JSON parse error!");
  }

  uint32_t requesterNodeId     = payload.value("source_node_id", 0u);
  uint32_t relayFlowId         = payload.value("relay_flow_id", 0u);
  uint32_t requestedBits       = payload.value("requested_bits", 0u);
  std::string assistMode       = payload.value("assist_mode", std::string("emergency"));
  uint32_t propagatedRemainingBits =
      payload.value("propagated_remaining_bits",
                    payload.value("propagated_target_bits", 0u));

  HTTPMessage::HttpStatus statusCode = HTTPMessage::HttpStatus::Ok;
  nlohmann::json jresp;

  if (requesterNodeId == 0 || requestedBits == 0)
  {
    statusCode = HTTPMessage::HttpStatus::BadRequest;
    jresp["granted_bits"] = 0;
    jresp["relay_flow_id"] = relayFlowId;
  }
  else if (GetNode()->GetId() <= requesterNodeId)
  {
    statusCode = HTTPMessage::HttpStatus::Conflict;
    jresp["granted_bits"] = 0;
    jresp["relay_flow_id"] = relayFlowId;
  }
  else if (m_enableRelayPathTargetPropagation &&
           assistMode != "preposition" &&
           relayFlowId != 0 &&
           propagatedRemainingBits == 0)
  {
    // A20 strict serve-side guard:
    // A path-borrow RELAY_ASSIST without propagated remaining ticket is stale/legacy.
    // Do not Fill(), do not consume QBuffer, do not update provider-side threshold.
    statusCode = HTTPMessage::HttpStatus::Conflict;
    jresp["granted_bits"] = 0;
    jresp["relay_flow_id"] = relayFlowId;

    NS_LOG_UNCOND("[A20-RELAY-ASSIST-SERVE-BLOCK] kms=" << GetNode()->GetId()
                  << " requesterNodeId=" << requesterNodeId
                  << " relayDst=" << relayFlowId
                  << " requestedBits=" << requestedBits
                  << " propagatedRemainingBits=" << propagatedRemainingBits
                  << " reason=missing_a20_propagated_ticket");
  }
  else
  {
    Ptr<SBuffer> requesterEnc = GetSBuffer(requesterNodeId, "dec");
    NS_ASSERT(requesterEnc);

    const uint32_t keySizeBits = requesterEnc->GetKeySize();

    requestedBits -= (requestedBits % keySizeBits);
    if (requestedBits == 0)
    {
      requestedBits = keySizeBits;
    }

    if (propagatedRemainingBits > 0)
    {
      propagatedRemainingBits -= (propagatedRemainingBits % keySizeBits);
      if (propagatedRemainingBits == 0)
      {
        propagatedRemainingBits = keySizeBits;
      }
    }

    uint32_t effectiveRequestedBits = requestedBits;

    if (m_enableRelayPathTargetPropagation && propagatedRemainingBits > 0)
    {
      effectiveRequestedBits = std::min(effectiveRequestedBits, propagatedRemainingBits);
      effectiveRequestedBits -= (effectiveRequestedBits % keySizeBits);

      if (effectiveRequestedBits == 0 &&
          propagatedRemainingBits >= keySizeBits &&
          requestedBits >= keySizeBits)
      {
        effectiveRequestedBits = keySizeBits;
      }

      NS_LOG_UNCOND("[A18-PATH-TICKET-ASSIST-APPLY] kms=" << GetNode()->GetId()
                    << " requesterNodeId=" << requesterNodeId
                    << " relayDst=" << relayFlowId
                    << " requestedBits=" << requestedBits
                    << " propagatedRemainingBits=" << propagatedRemainingBits
                    << " effectiveRequestedBits=" << effectiveRequestedBits);
    }

    /*FillResult fr = Fill(requesterNodeId,
                         "dec",
                         requestedBits,
                         FillReason::LOCAL_FILL);

    jresp["granted_bits"] = fr.grantedBits;
    jresp["relay_flow_id"] = relayFlowId;

    NS_LOG_UNCOND("[A11-OWNER-ASSIST-SERVE] kms=" << GetNode()->GetId()
                  << " requesterNodeId=" << requesterNodeId
                  << " relayDst=" << relayFlowId
                  << " requestedBits=" << requestedBits
                  << " grantedBits=" << fr.grantedBits);*/

   /*FillResult fr = Fill(requesterNodeId,
                     "dec",
                     requestedBits,
                     FillReason::RELAY_FEED);*/

    FillReason assistFillReason =
    (assistMode == "preposition")
        ? FillReason::PREPOSITION_FEED
        : FillReason::RELAY_FEED;

    /*FillResult fr = Fill(requesterNodeId,
                        "dec",
                        effectiveRequestedBits,  //requestedBits
                        assistFillReason);

    jresp["granted_bits"] = fr.grantedBits;
    jresp["relay_flow_id"] = relayFlowId;*/

    ////////////
        Ptr<QBuffer> assistQBufferBefore = GetQBuffer(requesterNodeId);
    NS_ASSERT(assistQBufferBefore);

    const uint32_t assistQBefore = assistQBufferBefore->GetBitCount();
    const uint32_t assistQThrBits = assistQBufferBefore->GetMthr();
    const uint32_t assistRelayFloorBits = assistQBufferBefore->GetRelayFeedFloorBits();
    const uint32_t assistKeySizeBits = assistQBufferBefore->GetKeySize();

    uint32_t assistAlignedHardFloorBits = m_relayHardFloorBits;
    if (assistKeySizeBits > 0 && assistAlignedHardFloorBits % assistKeySizeBits != 0)
    {
      assistAlignedHardFloorBits =
          ((assistAlignedHardFloorBits + assistKeySizeBits - 1) / assistKeySizeBits) * assistKeySizeBits;
    }

    const uint32_t assistEffectiveFloorBits =
        std::max(assistRelayFloorBits, assistAlignedHardFloorBits);

    NS_LOG_UNCOND("[A20-ASSIST-FILL-BEGIN] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " requesterNodeId=" << requesterNodeId
                  << " relayDst=" << relayFlowId
                  << " assistMode=" << assistMode
                  << " requestedBits=" << requestedBits
                  << " propagatedRemainingBits=" << propagatedRemainingBits
                  << " effectiveRequestedBits=" << effectiveRequestedBits
                  << " qBefore=" << assistQBefore
                  << " qThrBits=" << assistQThrBits
                  << " relayFloorBits=" << assistRelayFloorBits
                  << " alignedHardFloorBits=" << assistAlignedHardFloorBits
                  << " effectiveFloorBits=" << assistEffectiveFloorBits
                  << " keySizeBits=" << assistKeySizeBits);

    FillResult fr = Fill(requesterNodeId,
                        "dec",
                        effectiveRequestedBits,  //requestedBits
                        assistFillReason);

    const uint32_t assistQAfter = assistQBufferBefore->GetBitCount();

    NS_LOG_UNCOND("[A20-ASSIST-FILL-END] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " requesterNodeId=" << requesterNodeId
                  << " relayDst=" << relayFlowId
                  << " assistMode=" << assistMode
                  << " requestedBits=" << requestedBits
                  << " effectiveRequestedBits=" << effectiveRequestedBits
                  << " grantedBits=" << fr.grantedBits
                  << " qBefore=" << assistQBefore
                  << " qAfter=" << assistQAfter
                  << " qThrBits=" << assistQThrBits
                  << " relayFloorBits=" << assistRelayFloorBits
                  << " alignedHardFloorBits=" << assistAlignedHardFloorBits
                  << " effectiveFloorBits=" << assistEffectiveFloorBits
                  << " qBelowThrAfter=" << ((assistQAfter < assistQThrBits) ? 1 : 0)
                  << " qBelowFloorAfter=" << ((assistQAfter < assistEffectiveFloorBits) ? 1 : 0)
                  << " reserveUsedBelowThrBits=" << fr.reserveUsedBelowThrBits
                  << " servedWhileBelowThrBits=" << fr.servedWhileBelowThrBits
                  << " nearFloorEvents=" << fr.nearFloorEvents
                  << " minRemainingAboveFloorBits=" << fr.minRemainingAboveFloorBits);

    if (assistQAfter < assistEffectiveFloorBits)
    {
      NS_LOG_UNCOND("[A20-FLOOR-BREACH] t=" << Simulator::Now().GetSeconds()
                    << " source=ProcessRelayAssistRequest"
                    << " kms=" << GetNode()->GetId()
                    << " requesterNodeId=" << requesterNodeId
                    << " relayDst=" << relayFlowId
                    << " assistMode=" << assistMode
                    << " requestedBits=" << requestedBits
                    << " effectiveRequestedBits=" << effectiveRequestedBits
                    << " grantedBits=" << fr.grantedBits
                    << " qBefore=" << assistQBefore
                    << " qAfter=" << assistQAfter
                    << " qThrBits=" << assistQThrBits
                    << " relayFloorBits=" << assistRelayFloorBits
                    << " alignedHardFloorBits=" << assistAlignedHardFloorBits
                    << " effectiveFloorBits=" << assistEffectiveFloorBits);
    }

    jresp["granted_bits"] = fr.grantedBits;
    jresp["relay_flow_id"] = relayFlowId;
    /////////

    //
    Ptr<QBuffer> assistQBuffer = GetQBuffer(requesterNodeId);
    NS_ASSERT(assistQBuffer);

    if (fr.grantedBits > 0)
    {
      if (m_enableRelayPathTargetPropagation && relayFlowId != 0)
      {
        NS_LOG_UNCOND("[A18-PATH-TICKET-DEFER] kms=" << GetNode()->GetId()
                      << " requesterNodeId=" << requesterNodeId
                      << " relayDst=" << relayFlowId
                      << " grantedBits=" << fr.grantedBits
                      << " action=WAIT_FOR_FILL_COMMIT");
      }

      const uint32_t oldThrBits  = assistQBuffer->GetMthr();
      const uint32_t keySizeBits = assistQBuffer->GetKeySize();
      const uint32_t qLevelAfter = assistQBuffer->GetBitCount();

      uint32_t newThrBits = qLevelAfter;

            // zarovnání na velikost klíče
      newThrBits -= (newThrBits % keySizeBits);

      uint32_t alignedHardFloorBits = m_relayHardFloorBits;
      if (alignedHardFloorBits % keySizeBits != 0)
      {
        alignedHardFloorBits =
            ((alignedHardFloorBits + keySizeBits - 1) / keySizeBits) * keySizeBits;
      }

      const uint32_t effectiveFloorBits =
          std::max(assistQBuffer->GetRelayFeedFloorBits(), alignedHardFloorBits);

      // nikdy ne níž než relay floor ani hard floor
      newThrBits = std::max(newThrBits, effectiveFloorBits);

      // threshold smíme jen snižovat
      newThrBits = std::min(newThrBits, oldThrBits);

      if (newThrBits != oldThrBits)
      {
        assistQBuffer->SetMthr(newThrBits);
        assistQBuffer->SetThresholdBase(newThrBits);
        assistQBuffer->HoldManualThresholdFor(m_relayFeederBorrowCooldownSec);

        NS_LOG_UNCOND("[A16-ASSIST-GLOBAL-THR-SET] kms=" << GetNode()->GetId()
                      << " requesterNodeId=" << requesterNodeId
                      << " relayDst=" << relayFlowId
                      << " oldThrBits=" << oldThrBits
                      << " newThrBits=" << newThrBits
                      << " qLevelAfter=" << qLevelAfter
                      << " effectiveFloorBits=" << effectiveFloorBits
                      << " cooldownUntil="
                      << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec)
                      << " assistMode=" << assistMode);
      }
      else
      {
        NS_LOG_UNCOND("[A16-ASSIST-GLOBAL-THR-KEEP] kms=" << GetNode()->GetId()
                      << " requesterNodeId=" << requesterNodeId
                      << " relayDst=" << relayFlowId
                      << " thrBits=" << oldThrBits
                      << " qLevelAfter=" << qLevelAfter);
      }
    }
    //

    /*NS_LOG_UNCOND("[A11-OWNER-ASSIST-SERVE] kms=" << GetNode()->GetId()
                  << " requesterNodeId=" << requesterNodeId
                  << " relayDst=" << relayFlowId
                  << " requestedBits=" << requestedBits
                  << " grantedBits=" << fr.grantedBits
                  << " reserveUsedBelowThrBits=" << fr.reserveUsedBelowThrBits
                  << " servedWhileBelowThrBits=" << fr.servedWhileBelowThrBits
                  << " nearFloorEvents=" << fr.nearFloorEvents
                  << " minRemainingAboveFloorBits=" << fr.minRemainingAboveFloorBits
                  << " mode=relay_feed");*/


    if (assistMode == "preposition")
    {
      NS_LOG_UNCOND("[A15-PREPOSITION-SERVE] kms=" << GetNode()->GetId()
                    << " requesterNodeId=" << requesterNodeId
                    << " relayDst=" << relayFlowId
                    << " requestedBits=" << requestedBits
                    << " grantedBits=" << fr.grantedBits
                    << " reserveUsedBelowThrBits=" << fr.reserveUsedBelowThrBits
                    << " servedWhileBelowThrBits=" << fr.servedWhileBelowThrBits
                    << " nearFloorEvents=" << fr.nearFloorEvents
                    << " minRemainingAboveFloorBits=" << fr.minRemainingAboveFloorBits
                    << " mode=preposition_feed");
    }
    else
    {
      NS_LOG_UNCOND("[A11-OWNER-ASSIST-SERVE] kms=" << GetNode()->GetId()
                    << " requesterNodeId=" << requesterNodeId
                    << " relayDst=" << relayFlowId
                    << " requestedBits=" << requestedBits
                    << " grantedBits=" << fr.grantedBits
                    << " reserveUsedBelowThrBits=" << fr.reserveUsedBelowThrBits
                    << " servedWhileBelowThrBits=" << fr.servedWhileBelowThrBits
                    << " nearFloorEvents=" << fr.nearFloorEvents
                    << " minRemainingAboveFloorBits=" << fr.minRemainingAboveFloorBits
                    << " mode=relay_feed");
    }

  }

  HTTPMessage httpMessage;
  httpMessage.CreateResponse(statusCode, jresp.dump(), {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri()}
  });

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  SendToSocketPairKMS(socket, packet);
}

void
QKDKeyManagerSystemApplication::ProcessRelayAssistResponse(HTTPMessage headerIn, Ipv4Address from)
{
  NS_LOG_FUNCTION(this << from);

  auto it = m_httpRequestsQueryKMS.find(from);
  NS_ASSERT(it != m_httpRequestsQueryKMS.end());
  NS_ASSERT(!it->second.empty());

  HttpQuery query = it->second.front();

  uint32_t nextHop      = query.peerNodeId;
  uint32_t relayFlowId  = query.relay_flow_id;
  uint32_t grantedBits  = 0;

  try
  {
    nlohmann::json jresp = nlohmann::json::parse(headerIn.GetMessageBodyString());
    grantedBits = jresp.value("granted_bits", 0u);
  }
  catch(...)
  {
    grantedBits = 0;
  }

  /*if (grantedBits == 0 || headerIn.GetStatus() != HTTPMessage::HttpStatus::Ok)
  {
    m_relayOwnerAssistPendingByNextHop[nextHop] = false;
  }*/

  auto itPending = m_relayOwnerAssistPendingByNextHop.find(nextHop);

  if (grantedBits == 0 || headerIn.GetStatus() != HTTPMessage::HttpStatus::Ok)
  {
    uint32_t a20UpstreamHop = 0;
    uint32_t a20OriginKmNodeId = 0;
    uint64_t a20TxId = 0;
    bool a20PathAssistFail = false;

    if (m_enableRelayPathTargetPropagation && relayFlowId != 0)
    {
      auto itTxn = m_relayPathTxnByDst.find(relayFlowId);
      if (itTxn != m_relayPathTxnByDst.end())
      {
        const RelayPathTxnState& tx = itTxn->second;
        const double nowSec = Simulator::Now().GetSeconds();

        a20PathAssistFail =
            tx.active &&
            tx.waitingAck &&
            tx.txId != 0 &&
            nowSec <= tx.validUntilSec &&
            tx.downstreamKmNodeId == nextHop;

        if (a20PathAssistFail)
        {
          a20UpstreamHop = tx.upstreamKmNodeId;
          a20OriginKmNodeId = tx.originKmNodeId;
          a20TxId = tx.txId;
        }
      }
    }

    if (itPending != m_relayOwnerAssistPendingByNextHop.end())
    {
      itPending->second = PendingRelayOwnerAssist{};
    }

    if (a20PathAssistFail)
    {
      const std::string failReason = "owner_assist_zero_or_http_fail";

      NS_LOG_UNCOND("[A20-PATH-BORROW-STAGE-FAIL] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << relayFlowId
                    << " grantedBits=" << grantedBits
                    << " httpStatus=" << uint32_t(headerIn.GetStatus())
                    << " txId=" << a20TxId
                    << " origin=" << a20OriginKmNodeId
                    << " upstream=" << a20UpstreamHop
                    << " reason=" << failReason);

      if (a20OriginKmNodeId == GetNode()->GetId())
      {
        UpdateSourcePathFeedback(relayFlowId,
                                 false,
                                 0,
                                 a20TxId,
                                 failReason);

        FinishRelayPathTxn(relayFlowId,
                           "source_owner_assist_zero_or_http_fail");

        NS_LOG_UNCOND("[A20-PATH-BORROW-DONE-SOURCE] kms=" << GetNode()->GetId()
                      << " relayDst=" << relayFlowId
                      << " committedBits=0"
                      << " txId=" << a20TxId
                      << " success=0");
      }
      else if (a20UpstreamHop != 0)
      {
        SendRelayPathBorrowAck(a20UpstreamHop,
                               relayFlowId,
                               a20TxId,
                               a20OriginKmNodeId,
                               0,
                               false,
                               failReason);

        FinishRelayPathTxn(relayFlowId,
                           "owner_assist_zero_or_http_fail_ack_sent_upstream");
      }
      else
      {
        FinishRelayPathTxn(relayFlowId,
                           "owner_assist_zero_or_http_fail_no_upstream");
      }
    }
  }
  /*else
  {
    if (itPending != m_relayOwnerAssistPendingByNextHop.end())
    {
      itPending->second.grantedBits = grantedBits;
    }
  }*/
  else
  {
    if (itPending != m_relayOwnerAssistPendingByNextHop.end())
    {
      itPending->second.grantedBits = grantedBits;

      /*if (grantedBits > 0)
      {
        m_lastRelayPulseSecByNextHop[nextHop] = Simulator::Now().GetSeconds();
        m_relayPulseSpentByNextHop[nextHop] = true;
        m_relayEmergencyStreakByDst[relayFlowId] = 0;

        const uint32_t committedRelayDst = relayFlowId;

        NS_LOG_UNCOND("[A13-PULSE-COMMIT] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << committedRelayDst
                      << " grantedBits=" << grantedBits
                      << " cooldownUntil="
                      << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));
      }*/

      if (grantedBits > 0)
      {
        const double nowSec = Simulator::Now().GetSeconds();

        m_lastRelayBorrowSec[relayFlowId] = nowSec;
        m_lastFeederBorrowSec[nextHop] = nowSec;

        m_lastRelayPulseSecByNextHop[nextHop] = nowSec;
        m_relayPulseSpentByNextHop[nextHop] = true;
        m_relayEmergencyStreakByDst[relayFlowId] = 0;

        const uint32_t committedRelayDst = relayFlowId;
        const bool wasPreposition = itPending->second.preposition;


        if (wasPreposition)
        {
          NS_LOG_UNCOND("[A15-PREPOSITION-GRANT] kms=" << GetNode()->GetId()
                        << " nextHop=" << nextHop
                        << " relayDst=" << committedRelayDst
                        << " grantedBits=" << grantedBits
                        << " cooldownUntil="
                        << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));
        }
        else
        {
          NS_LOG_UNCOND("[A13-PULSE-COMMIT] kms=" << GetNode()->GetId()
                        << " nextHop=" << nextHop
                        << " relayDst=" << committedRelayDst
                        << " grantedBits=" << grantedBits
                        << " cooldownUntil="
                        << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));
        }
      }
  }
}

  uint32_t pendingFlag = 0;
  uint32_t pendingRelayDst = 0;

  auto itPendingLog = m_relayOwnerAssistPendingByNextHop.find(nextHop);
  if (itPendingLog != m_relayOwnerAssistPendingByNextHop.end())
  {
    pendingFlag = itPendingLog->second.armed ? 1 : 0;
    pendingRelayDst = itPendingLog->second.relayDstKmNodeId;
  }

  NS_LOG_UNCOND("[A11-OWNER-ASSIST-RSP] kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDst=" << relayFlowId
                << " pendingRelayDst=" << pendingRelayDst
                << " grantedBits=" << grantedBits
                << " httpStatus=" << uint32_t(headerIn.GetStatus())
                << " pending=" << pendingFlag);

  if (relayFlowId == 19 || pendingRelayDst == 19)
  {
    NS_LOG_UNCOND("[A17-FAR-HOP-RSP] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayFlowId
                  << " pendingRelayDst=" << pendingRelayDst
                  << " grantedBits=" << grantedBits
                  << " httpStatus=" << uint32_t(headerIn.GetStatus())
                  << " pending=" << pendingFlag);
  }

  HttpKMSCompleteQuery(from);
}

///

Ptr<QKDControl>
QKDKeyManagerSystemApplication::GetController()
{
    NS_LOG_FUNCTION(this);
    return m_controller;
}
Ptr<QKDControl>
QKDKeyManagerSystemApplication::GetController() const
{
    NS_LOG_FUNCTION(this);
    return m_controller;
}

void
QKDKeyManagerSystemApplication::SetPeerKmAddress(uint32_t dstKmNodeId, Ipv4Address dstKmAddress)
{
  NS_LOG_FUNCTION(this << dstKmNodeId << dstKmAddress);
  m_peerAddressTable.insert(std::make_pair(dstKmNodeId, dstKmAddress));
}

Ipv4Address
QKDKeyManagerSystemApplication::GetPeerKmAddress(uint32_t dstKmNodeId)
{
  NS_LOG_FUNCTION(this << dstKmNodeId);
  Ipv4Address address;
  auto it = m_peerAddressTable.find(dstKmNodeId);
  if(it!=m_peerAddressTable.end())
    address = it->second;
  else
    NS_LOG_ERROR(this << "Entry not found");

  return address;
}

std::string
QKDKeyManagerSystemApplication::GetSBufferTypeName(Ptr<SBuffer> sb)
{
  if (!sb)
  {
    return "NULL";
  }

  switch (sb->GetType())
  {
    case SBuffer::Type::LOCAL_SBUFFER:
      return "LOCAL";
    case SBuffer::Type::RELAY_SBUFFER:
      return "RELAY";
    case SBuffer::Type::STREAM_SBUFFER:
      return "STREAM";
    case SBuffer::Type::E2E_SESSION:
      return "E2E_SESSION";
    case SBuffer::Type::LOCAL_SESSION:
      return "LOCAL_SESSION";
    default:
      return "UNKNOWN";
  }
}

std::string
QKDKeyManagerSystemApplication::GetSBufferDiagKey(uint32_t dstKmNodeId,
                                                  const std::string& direction,
                                                  Ptr<SBuffer> sb)
{
  std::ostringstream oss;
  oss << "kms=" << GetNode()->GetId()
      << "|dst=" << dstKmNodeId
      << "|dir=" << direction
      << "|type=" << GetSBufferTypeName(sb);

  return oss.str();
}

void
QKDKeyManagerSystemApplication::LogSBufferDiag(const std::string& tag,
                                               const std::string& reason,
                                               uint32_t dstKmNodeId,
                                               const std::string& direction,
                                               Ptr<SBuffer> sb,
                                               const std::string& appId,
                                               uint32_t requiredBits)
{
  const double nowSec = Simulator::Now().GetSeconds();

  if (!sb)
  {
    NS_LOG_UNCOND("[" << tag << "] t=" << nowSec
                  << " kms=" << GetNode()->GetId()
                  << " dstKmNodeId=" << dstKmNodeId
                  << " direction=" << direction
                  << " type=NULL"
                  << " appId=" << appId
                  << " reason=" << reason
                  << " requiredBits=" << requiredBits);
    return;
  }

  const std::string diagKey = GetSBufferDiagKey(dstKmNodeId, direction, sb);

  const uint32_t state = sb->GetState();
  const uint32_t readyBits = sb->GetSBitCount();
  const uint32_t totalBits = sb->GetBitCount();

  auto& st = m_sbufDiagStats[diagKey];

  if (!st.initialized)
  {
    st.initialized = true;
    st.lastSampleSec = nowSec;
    st.lastState = state;
    st.minReadyBits = readyBits;
    st.minTotalBits = totalBits;
  }
  else
  {
    double dt = nowSec - st.lastSampleSec;
    if (dt < 0.0)
    {
      dt = 0.0;
    }

    switch (st.lastState)
    {
      case QBuffer::QSTATUS_READY:
        st.timeReadySec += dt;
        break;
      case QBuffer::QSTATUS_WARNING:
        st.timeWarningSec += dt;
        break;
      case QBuffer::QSTATUS_CHARGING:
        st.timeChargingSec += dt;
        break;
      case QBuffer::QSTATUS_EMPTY:
        st.timeEmptySec += dt;
        break;
      default:
        st.timeOtherSec += dt;
        break;
    }

    if (readyBits < st.minReadyBits)
    {
      st.minReadyBits = readyBits;
    }

    if (totalBits < st.minTotalBits)
    {
      st.minTotalBits = totalBits;
    }

    st.lastSampleSec = nowSec;
    st.lastState = state;
  }

  st.samples += 1;

  NS_LOG_UNCOND("[" << tag << "] t=" << nowSec
                << " kms=" << GetNode()->GetId()
                << " dstKmNodeId=" << dstKmNodeId
                << " direction=" << direction
                << " type=" << GetSBufferTypeName(sb)
                << " appId=" << appId
                << " reason=" << reason
                << " requiredBits=" << requiredBits
                << " readyBits=" << readyBits
                << " totalBits=" << totalBits
                << " keyCount=" << sb->GetSKeyCount()
                << " defaultKeyCount=" << sb->GetDefaultKeyCount()
                << " keySizeBits=" << sb->GetKeySize()
                << " mMin=" << sb->GetMmin()
                << " mThr=" << sb->GetMthr()
                << " mMax=" << sb->GetMmax()
                << " state=" << state
                << " minReadyBits=" << st.minReadyBits
                << " minTotalBits=" << st.minTotalBits
                << " samples=" << st.samples
                << " failCount=" << st.failCount
                << " failBits=" << st.failBits
                << " servedCount=" << st.servedCount
                << " servedBits=" << st.servedBits);
}

void
QKDKeyManagerSystemApplication::NoteSBufferDiagFail(const std::string& reason,
                                                    uint32_t dstKmNodeId,
                                                    const std::string& direction,
                                                    Ptr<SBuffer> sb,
                                                    const std::string& appId,
                                                    uint32_t requiredBits)
{
  const std::string diagKey = GetSBufferDiagKey(dstKmNodeId, direction, sb);

  auto& st = m_sbufDiagStats[diagKey];
  st.failCount += 1;
  st.failBits += requiredBits;

  LogSBufferDiag("SBUF-DIAG-FAIL",
                 reason,
                 dstKmNodeId,
                 direction,
                 sb,
                 appId,
                 requiredBits);
}

void
QKDKeyManagerSystemApplication::NoteSBufferDiagServed(const std::string& reason,
                                                      uint32_t dstKmNodeId,
                                                      const std::string& direction,
                                                      Ptr<SBuffer> sb,
                                                      const std::string& appId,
                                                      uint32_t servedBits)
{
  const std::string diagKey = GetSBufferDiagKey(dstKmNodeId, direction, sb);

  auto& st = m_sbufDiagStats[diagKey];
  st.servedCount += 1;
  st.servedBits += servedBits;

  LogSBufferDiag("SBUF-DIAG-SERVED",
                 reason,
                 dstKmNodeId,
                 direction,
                 sb,
                 appId,
                 servedBits);
}

void
QKDKeyManagerSystemApplication::PrintSBufferDiagSummary()
{
  for (const auto& kv : m_sbufDiagStats)
  {
    const std::string& diagKey = kv.first;
    const SBufferDiagStats& st = kv.second;

    NS_LOG_UNCOND("[SBUF-DIAG-SUMMARY] kms=" << GetNode()->GetId()
                  << " key=" << diagKey
                  << " samples=" << st.samples
                  << " minReadyBits=" << st.minReadyBits
                  << " minTotalBits=" << st.minTotalBits
                  << " timeReadySec=" << st.timeReadySec
                  << " timeWarningSec=" << st.timeWarningSec
                  << " timeChargingSec=" << st.timeChargingSec
                  << " timeEmptySec=" << st.timeEmptySec
                  << " timeOtherSec=" << st.timeOtherSec
                  << " failCount=" << st.failCount
                  << " failBits=" << st.failBits
                  << " servedCount=" << st.servedCount
                  << " servedBits=" << st.servedBits);
  }
}


void
QKDKeyManagerSystemApplication::CreateQBuffer(
  uint32_t dstId,
  Ptr<QBuffer> bufferConf
)
{
  NS_LOG_FUNCTION(this << dstId);
  //Create Q-Buffer
  Ptr<QBuffer> buffer = CreateObject<QBuffer>();
  buffer->Init(
    dstId,
    bufferConf->GetMmin(),
    bufferConf->GetMthr(),
    bufferConf->GetMmax(),
    bufferConf->GetBitCount(),
    bufferConf->GetKeySize()
  );

  buffer->SetIndex( m_qbuffersVector.size() );
  m_qbuffers.insert(std::make_pair(dstId, buffer) );
  m_qbuffersVector.push_back(buffer);

  NS_LOG_FUNCTION(this << "NEW QBUFFER created on KMS " << GetNode()->GetId() << "  with index " << buffer->GetIndex() << " - " << m_qbuffersVector.size() );;

  m_link_states.insert(std::make_pair(dstId, 3));
  //Create S-Buffers for this Q-Buffer

  Ptr<SBuffer> SBufferEnc = CreateObject<SBuffer>();
  SBufferEnc->SetRemoteNodeId(dstId);
  SBufferEnc->Initialize(); 
  SBufferEnc->SetDescription ("-Encryption");
  m_keys_enc.insert(std::make_pair(dstId, SBufferEnc));
  SBufferEnc->SetIndex( m_qbuffersVector.size() ); 
  m_qbuffersVector.push_back(SBufferEnc);
  m_qbuffers.insert(std::make_pair(dstId, buffer) );
  NS_LOG_FUNCTION(this << "NEW SBUFFER:ENC created on KMS " << GetNode()->GetId() << "  with index " << SBufferEnc->GetIndex() << " - " << m_qbuffersVector.size() );;

  Ptr<SBuffer> SBufferDec = CreateObject<SBuffer>(); 
  SBufferDec->SetRemoteNodeId(dstId);
  SBufferDec->Initialize();
  SBufferDec->SetDescription ("-Decryption");
  m_keys_dec.insert(std::make_pair(dstId, SBufferDec));
  SBufferDec->SetIndex( m_qbuffersVector.size() );
  m_qbuffersVector.push_back(SBufferDec);
  m_qbuffers.insert(std::make_pair(dstId, buffer) );
  NS_LOG_FUNCTION(this << "NEW SBUFFER:DNC created on KMS " << GetNode()->GetId() << "  with index " << SBufferDec->GetIndex() << " - " << m_qbuffersVector.size() );;
 
  StartSBufferClients(dstId);
}

void
QKDKeyManagerSystemApplication::StartSBufferClients(uint32_t dstKmNodeId)
{
  NS_LOG_FUNCTION(this << dstKmNodeId);

  //First initialize S-buffers(symmetric enc and dec capacities)
  auto it = m_keys_enc.find(dstKmNodeId);
  if(it!=m_keys_enc.end())
  {
    it->second->Initialize();
    it->second->SetRemoteNodeId(dstKmNodeId);
    it->second->SetKeySize(
        GetQBuffer(dstKmNodeId)->GetKeySize() //Not USED, nor important!
    );
    it->second->SetType(SBuffer::Type::LOCAL_SBUFFER);
  }else
    NS_LOG_FUNCTION(this << "Unexpected error: s-buffer(enc) not found!");

  auto it1 = m_keys_dec.find(dstKmNodeId);
  if(it1!=m_keys_dec.end())
  {
    it1->second->Initialize();
    it1->second->SetRemoteNodeId(dstKmNodeId);
    it1->second->SetKeySize(
        GetQBuffer(dstKmNodeId)->GetKeySize() //Not USED, nor important!
    );
    it1->second->SetType(SBuffer::Type::LOCAL_SBUFFER);
  }else
    NS_LOG_FUNCTION(this << "Unexpected error: s-buffer(dec) not found!");

  //Only primary KM node decides to FILL the S-Buffers if possible
  if(GetNode()->GetId() > dstKmNodeId)
    SBufferClientCheck(dstKmNodeId);
}

void
QKDKeyManagerSystemApplication::SBufferClientCheck(uint32_t dstKmNodeId)
{
  NS_LOG_FUNCTION(this << dstKmNodeId);

  //Differentiate LOCAL_SBUFFER and RELAY_SBUFFER
  auto ie = m_keys_enc.find(dstKmNodeId); //Fetch s-buffer
  NS_ASSERT(ie != m_keys_enc.end());

    LogSBufferDiag("SBUF-DIAG",
                 "client_check_enc",
                 dstKmNodeId,
                 "enc",
                 ie->second,
                 "",
                 0);

  auto diagDecIt = m_keys_dec.find(dstKmNodeId);
  if (diagDecIt != m_keys_dec.end())
  {
    LogSBufferDiag("SBUF-DIAG",
                   "client_check_dec",
                   dstKmNodeId,
                   "dec",
                   diagDecIt->second,
                   "",
                   0);
  }


  //LOCAL_SBUFFER, Fill from Q-Buffer
  if(ie->second->GetType() == SBuffer::Type::LOCAL_SBUFFER)
  {
    NS_LOG_FUNCTION(this << "Checking SBuffer::Type::LOCAL_SBUFFER");

    //Check also the dec buffer for LOCAL_SBUFFER type
    auto id = m_keys_dec.find(dstKmNodeId);
    NS_ASSERT(id != m_keys_dec.end());

    //Check buffers states
    uint32_t encState = ie->second->GetState();
    NS_LOG_FUNCTION(this << "LOCAL_SBUFFER::State::Enc" << encState << ie->second->GetBitCount() ); //testing

    uint32_t decState = id->second->GetState();
    NS_LOG_FUNCTION(this << "LOCAL_SBUFFER::State::Dec" << decState << id->second->GetBitCount() ); //testing

    //If Q-Buffer is EMPTY then we cannot fill S-Buffers!
    if(GetQBuffer(dstKmNodeId)->GetState() == 3)
    {
      NS_LOG_FUNCTION(this << "QBuffer is EMPTY! Exiting!");
      UpdateLinkState(dstKmNodeId);
      return; //Force exit from function!
    }

    NS_LOG_FUNCTION(this 
      << "BitCount: " << ie->second->GetSBitCount() 
      << "\n SBitCount: " << ie->second->GetBitCount() 
      << "\n Max: " << ie->second->GetMmax() 
    );

    /*if(
      ie->second->GetBitCount() >= ie->second->GetMmax() &&
      id->second->GetBitCount() >= id->second->GetMmax()
    ){
      NS_LOG_FUNCTION(this << "SBuffers are full! No need for fill!");
      return;
    }

    //Amount of keys available at Q-buffer
    uint32_t qBufferBits = GetQBuffer(dstKmNodeId)->GetBitCount() - GetQBuffer(dstKmNodeId)->GetMmin();
    uint32_t encDemand = ie->second->GetMmax() - ie->second->GetBitCount();
    uint32_t decDemand = id->second->GetMmax() - id->second->GetBitCount();*/
        if(
      ie->second->GetBitCount() >= ie->second->GetMmax() &&
      id->second->GetBitCount() >= id->second->GetMmax()
    ){
      NS_LOG_FUNCTION(this << "SBuffers are full! No need for fill!");
      return;
    }

    Ptr<QBuffer> qBuffer = GetQBuffer(dstKmNodeId);
    NS_ASSERT(qBuffer);

    const uint32_t qLevelBits = qBuffer->GetBitCount();
    const uint32_t qThrBits   = qBuffer->GetMthr();
    const uint32_t keySizeBits = ie->second->GetKeySize();

    // A11 local-fill guard:
    // if this LOCAL_SBUFFER is the feeder used by the fixed winner relay flow,
    // keep a small protected headroom above qThr and skip LOCAL fill when Q is too low.
    /*if (IsFixedWinnerFeeder(dstKmNodeId))
    {
      const uint32_t reserveBits = GetFixedWinnerFeederReserveBits(keySizeBits);
      const uint32_t minHeadroomBits = qThrBits + reserveBits;

      if (qLevelBits <= minHeadroomBits)
      {
        NS_LOG_UNCOND("[A11-LOCAL-FILL-BLOCKED] kms=" << GetNode()->GetId()
                      << " feederNextHop=" << dstKmNodeId
                      << " protectedDst=" << m_relayFixedWinnerDst
                      << " qLevelBits=" << qLevelBits
                      << " qThrBits=" << qThrBits
                      << " reserveBits=" << reserveBits
                      << " minHeadroomBits=" << minHeadroomBits);
        return;
      }
    }*/

    /*if (IsFixedWinnerFeeder(dstKmNodeId))
    {
      const uint32_t reserveBits = GetFixedWinnerFeederReserveBits(keySizeBits);
      //const uint32_t minHeadroomBits = qThrBits + reserveBits;
      const uint32_t minHeadroomBits = qThrBits;

      if (qLevelBits <= minHeadroomBits)
      {
        NS_LOG_UNCOND("[A16-LOCAL-FILL-BLOCKED] kms=" << GetNode()->GetId()
                      << " feederNextHop=" << dstKmNodeId
                      << " protectedDst=" << m_relayFixedWinnerDst
                      << " qLevelBits=" << qLevelBits
                      << " qThrBits=" << qThrBits
                      << " reserveBits=" << reserveBits
                      << " minHeadroomBits=" << minHeadroomBits);
        return;
      }
    }*/

    /*const bool hasRelayContender =
    m_enableMultiDownstreamSelection &&
    HasRelayContenderOnNextHop(dstKmNodeId);

    if (hasRelayContender)
    {
      uint32_t relayReserveBits =
          GetRelayBorrowBudgetBits(dstKmNodeId, keySizeBits);

      if (relayReserveBits == 0)
      {
        relayReserveBits =
            (m_relayBorrowBatchCapBits > 0)
                ? m_relayBorrowBatchCapBits
                : keySizeBits;
      }

      relayReserveBits -= (relayReserveBits % keySizeBits);
      if (relayReserveBits == 0)
      {
        relayReserveBits = keySizeBits;
      }

      const uint32_t minHeadroomBits = qThrBits + relayReserveBits;

      if (qLevelBits <= minHeadroomBits)
      {
        NS_LOG_UNCOND("[A18-LOCAL-FILL-BLOCKED] kms=" << GetNode()->GetId()
                      << " feederNextHop=" << dstKmNodeId
                      << " hasRelayContender=1"
                      << " qLevelBits=" << qLevelBits
                      << " qThrBits=" << qThrBits
                      << " relayReserveBits=" << relayReserveBits
                      << " minHeadroomBits=" << minHeadroomBits);
        return;
      }
    }*/

    const bool hasRelayContender =
    m_enableRelayAwareFill &&
    m_enableMultiDownstreamSelection &&
    HasRelayContenderOnNextHop(dstKmNodeId);

    if (hasRelayContender && !m_enablePeriodicRelayBorrowTicket)
    {
      // Old non-ticket path only.
      const uint32_t minHeadroomBits = qThrBits;

      if (qLevelBits <= minHeadroomBits)
      {
        NS_LOG_UNCOND("[A18-LOCAL-FILL-BLOCKED] kms=" << GetNode()->GetId()
                      << " feederNextHop=" << dstKmNodeId
                      << " hasRelayContender=1"
                      << " mode=winner_only_below_thr"
                      << " qLevelBits=" << qLevelBits
                      << " qThrBits=" << qThrBits
                      << " minHeadroomBits=" << minHeadroomBits);
        return;
      }
    }

    //Amount of keys available at Q-buffer
    uint32_t qBufferBits = qLevelBits - qBuffer->GetMmin();
    uint32_t encDemand = ie->second->GetMmax() - ie->second->GetBitCount();
    uint32_t decDemand = id->second->GetMmax() - id->second->GetBitCount();

    if(encState && decState)
    { //Both enc and dec s-buffers require charging(states != READY)
        double decreaseProcentage = 0.05;
        while(encDemand + decDemand > qBufferBits){
          encDemand -= encDemand*decreaseProcentage;
          decDemand -= decDemand*decreaseProcentage;
        }
        //17.3.
        //Fill(dstKmNodeId, "enc", encDemand);
        //Fill(dstKmNodeId, "dec", decDemand);

        ////////17.3.
        Fill(dstKmNodeId, "enc", encDemand, FillReason::LOCAL_FILL);
        Fill(dstKmNodeId, "dec", decDemand, FillReason::LOCAL_FILL);
        ////
    }else if(encState){
        if(encDemand > qBufferBits)
          encDemand = qBufferBits; //Assign all available key material from q-buffer
        //Fill(dstKmNodeId, "enc", encDemand);
        Fill(dstKmNodeId, "enc", encDemand, FillReason::LOCAL_FILL);
        ///
    }else if(decState){
        if(decDemand > qBufferBits)
          decDemand = qBufferBits; //Assign all available key material from q-buffer
          //17.3.
        //Fill(dstKmNodeId, "dec", decDemand);
        Fill(dstKmNodeId, "dec", decDemand, FillReason::LOCAL_FILL);
        //////
    }else
        NS_LOG_FUNCTION(this << "LOCAL_SBUFFER(s)" << dstKmNodeId << "are in READY state!");

  }

  else if(ie->second->GetType() == SBuffer::Type::RELAY_SBUFFER)
  { // RELAY_SBUFFER

    NS_LOG_FUNCTION(this << "Checking SBuffer::Type::RELAY_SBUFFER");

    uint32_t encState = ie->second->GetState();
    NS_LOG_FUNCTION(this << "RELAY_SBUFFER::State" << encState);

    if (encState)
    {
      QKDLocationRegisterEntry conn = GetController()->GetRoute(dstKmNodeId);
      uint32_t nextHop = conn.GetNextHop();

      //
      const bool feederPrimaryOwner = (GetNode()->GetId() > nextHop);

      uint32_t encDemand = ie->second->GetMmax() - ie->second->GetBitCount();

      Ptr<SBuffer> sBuffer = GetSBuffer(nextHop, "enc");
      NS_ASSERT(sBuffer);

      uint32_t sBufferBits = sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize();
      const uint32_t keySizeBits = ie->second->GetKeySize();

      //
      //

      // Keep original baseline batching limit
      if (20 * keySizeBits < encDemand)
      {
        encDemand = 20 * keySizeBits;
      }

      uint32_t availableBitsForThisFlow = sBufferBits;

      ////////////
      /*const bool isFixedWinner =
          m_enableRelayFixedWinnerDebug &&
          (m_relayFixedWinnerDst != 0) &&
          (dstKmNodeId == m_relayFixedWinnerDst);

      const bool sharesWinnerFeeder =
          SharesFeederWithFixedWinner(dstKmNodeId, nextHop);

      const bool protectedWinnerCanBorrow =
        sharesWinnerFeeder &&
        m_enableRelayFixedWinnerDebug &&
        (m_relayFixedWinnerDst != 0);*/

        /*const uint32_t protectedWinnerDst =
            GetProtectedRelayWinnerForNextHop(nextHop);

        const uint32_t arbitrationWinnerDst =
            GetRelayArbitrationWinnerForNextHop(nextHop);

        const bool feederHasArbitrationWinner = (arbitrationWinnerDst != 0);
        const bool isArbitrationWinner =
            feederHasArbitrationWinner &&
            (dstKmNodeId == arbitrationWinnerDst);

        const bool protectedWinnerCanBorrow = feederHasArbitrationWinner;

        if (!isArbitrationWinner && protectedWinnerCanBorrow)
        {
          const uint32_t reserveBits =
              GetFixedWinnerFeederReserveBits(keySizeBits);

          if (availableBitsForThisFlow > reserveBits)
          {
            availableBitsForThisFlow -= reserveBits;
          }
          else
          {
            availableBitsForThisFlow = 0;
          }

          NS_LOG_UNCOND("[A17-FEEDER-RESERVE-GUARD] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " protectedDst=" << protectedWinnerDst
                        << " arbitrationDst=" << arbitrationWinnerDst
                        << " nextHop=" << nextHop
                        << " feederBits=" << sBufferBits
                        << " reserveBits=" << reserveBits
                        << " availableBitsForThisFlow=" << availableBitsForThisFlow
                        << " protectedWinnerCanBorrow=" << 1);*/


    /*const uint32_t protectedWinnerDst =
    m_enableMultiDownstreamSelection
        ? GetProtectedRelayWinnerForNextHop(nextHop)
        : 0u;

    const uint32_t arbitrationWinnerDst =
        m_enableMultiDownstreamSelection
            ? GetRelayArbitrationWinnerForNextHop(nextHop)
            : 0u;*/

    uint32_t protectedWinnerDst = 0u;
    uint32_t arbitrationWinnerDst = 0u;

    if (m_enableMultiDownstreamSelection)
    {
      protectedWinnerDst = GetProtectedRelayWinnerForNextHop(nextHop);

      arbitrationWinnerDst =
          (protectedWinnerDst != 0)
              ? protectedWinnerDst
              : GetRelayArbitrationWinnerForNextHop(nextHop);

      // Keep logs / guards consistent:
      // if arbitration already chose a winner but no committed protected winner
      // exists yet, treat the selected arbitration winner as the currently
      // protected branch for this local decision step.
      if (protectedWinnerDst == 0 && arbitrationWinnerDst != 0)
      {
        protectedWinnerDst = arbitrationWinnerDst;
      }
    }

    const bool feederHasArbitrationWinner =
        m_enableMultiDownstreamSelection &&
        (arbitrationWinnerDst != 0);

    const bool isArbitrationWinner =
        feederHasArbitrationWinner &&
        (dstKmNodeId == arbitrationWinnerDst);

    const bool protectedWinnerCanBorrow = feederHasArbitrationWinner;

    // A18.5: hard winner gate
    // If A12 secondary sharing is disabled, non-winner flows are fully blocked
    // on a feeder that already has an arbitration winner.
    /*const bool hardWinnerGateActive =
        feederHasArbitrationWinner &&
        !m_enableA12SecondaryRelayShare;*/



    /*const uint32_t gateBandBits =
    (m_relayContentionEnterBandBits > 0)
        ? m_relayContentionEnterBandBits
        : keySizeBits;*/


    /*const uint32_t gateBandBits = keySizeBits;

    Ptr<QBuffer> gateQBuffer = GetQBuffer(nextHop);
    NS_ASSERT(gateQBuffer);

    const uint32_t qLevelGate = gateQBuffer->GetBitCount();
    const uint32_t qThrGate   = GetRelayActiveThresholdBits(nextHop);

    const bool nearThresholdGateZone =
        (qLevelGate <= (qThrGate + gateBandBits));

    const bool belowThresholdZone =
        (qLevelGate < qThrGate);

    const bool winnerOnlyBelowThrMode =
        m_enablePeriodicRelayWinnerOverlay ||
        m_enablePeriodicRelayBorrowTicket;

    const bool hardWinnerGateActive =
        feederHasArbitrationWinner &&
        !m_enableA12SecondaryRelayShare &&
        (winnerOnlyBelowThrMode ? belowThresholdZone
                                : nearThresholdGateZone);
    const bool winnerGateBlocked =
        hardWinnerGateActive &&
        !isArbitrationWinner;*/

    Ptr<QBuffer> gateQBuffer = GetQBuffer(nextHop);
    NS_ASSERT(gateQBuffer);

    const uint32_t qLevelGate = gateQBuffer->GetBitCount();
    const uint32_t qThrGate   = GetRelayActiveThresholdBits(nextHop);

    // Borrow-only model:
    // do NOT block ordinary feeder service above/between thresholds.
    // Arbitration winner is used only for below-threshold borrow / assist logic.
    const bool hardWinnerGateActive = false;
    const bool winnerGateBlocked = false;


    uint32_t effectiveDemand = encDemand;
    if (effectiveDemand > availableBitsForThisFlow)
    {
      effectiveDemand = availableBitsForThisFlow;
    }

    bool localFillPending = false;
    auto pendIt = m_relayLocalFillPendingByNextHop.find(nextHop);
    if (pendIt != m_relayLocalFillPendingByNextHop.end())
    {
      localFillPending = pendIt->second;
    }

    NS_LOG_UNCOND("[A17-RELAY-CANDIDATE] kms=" << GetNode()->GetId()
                  << " relayDst=" << dstKmNodeId
                  << " protectedDst=" << protectedWinnerDst
                  << " arbitrationDst=" << arbitrationWinnerDst
                  << " nextHop=" << nextHop
                  << " encDemand=" << encDemand
                  << " effectiveDemand=" << effectiveDemand
                  << " feederBits=" << sBufferBits
                  << " availableBitsForThisFlow=" << availableBitsForThisFlow
                  << " localFillPending=" << (localFillPending ? 1 : 0)
                  << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
                  << " feederHasArbitrationWinner=" << (feederHasArbitrationWinner ? 1 : 0)
                  << " hardWinnerGateActive=" << (hardWinnerGateActive ? 1 : 0)
                  << " winnerGateBlocked=" << (winnerGateBlocked ? 1 : 0)
                  << " protectedWinnerCanBorrow=" << (protectedWinnerCanBorrow ? 1 : 0));

        

        /*uint32_t effectiveDemand = encDemand;
        if (effectiveDemand > availableBitsForThisFlow)
        {
          effectiveDemand = availableBitsForThisFlow;
        }

        bool localFillPending = false;
        auto pendIt = m_relayLocalFillPendingByNextHop.find(nextHop);
        if (pendIt != m_relayLocalFillPendingByNextHop.end())
        {
          localFillPending = pendIt->second;
        }

        NS_LOG_UNCOND("[A17-RELAY-CANDIDATE] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " protectedDst=" << protectedWinnerDst
                      << " arbitrationDst=" << arbitrationWinnerDst
                      << " nextHop=" << nextHop
                      << " encDemand=" << encDemand
                      << " effectiveDemand=" << effectiveDemand
                      << " feederBits=" << sBufferBits
                      << " availableBitsForThisFlow=" << availableBitsForThisFlow
                      << " localFillPending=" << (localFillPending ? 1 : 0)
                      << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
                      << " feederHasArbitrationWinner=" << (feederHasArbitrationWinner ? 1 : 0)
                      << " protectedWinnerCanBorrow=" << (protectedWinnerCanBorrow ? 1 : 0));*/





      /*if (!isFixedWinner && protectedWinnerCanBorrow)
      {
        const uint32_t reserveBits = GetFixedWinnerFeederReserveBits(keySizeBits);

        if (availableBitsForThisFlow > reserveBits)
        {
          availableBitsForThisFlow -= reserveBits;
        }
        else
        {
          availableBitsForThisFlow = 0;
        }

        NS_LOG_UNCOND("[A11-FEEDER-RESERVE-GUARD] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " protectedDst=" << m_relayFixedWinnerDst
                      << " nextHop=" << nextHop
                      << " feederBits=" << sBufferBits
                      << " reserveBits=" << reserveBits
                      << " availableBitsForThisFlow=" << availableBitsForThisFlow
                      << " protectedWinnerCanBorrow=" << 1);
      }

      uint32_t effectiveDemand = encDemand;
      if (effectiveDemand > availableBitsForThisFlow)
      {
        effectiveDemand = availableBitsForThisFlow;
      }

      ////////////////////
      bool localFillPending = false;
      auto pendIt = m_relayLocalFillPendingByNextHop.find(nextHop);
      if (pendIt != m_relayLocalFillPendingByNextHop.end())
      {
        localFillPending = pendIt->second;
      }

      NS_LOG_UNCOND("[A11-RELAY-CANDIDATE] kms=" << GetNode()->GetId()
              << " relayDst=" << dstKmNodeId
              << " nextHop=" << nextHop
              << " encDemand=" << encDemand
              << " effectiveDemand=" << effectiveDemand
              << " feederBits=" << sBufferBits
              << " availableBitsForThisFlow=" << availableBitsForThisFlow
              << " localFillPending=" << (localFillPending ? 1 : 0)
              << " isFixedWinner=" << (isFixedWinner ? 1 : 0)
              << " sharesWinnerFeeder=" << (sharesWinnerFeeder ? 1 : 0)
              << " protectedWinnerCanBorrow=" << (protectedWinnerCanBorrow ? 1 : 0));*/

      Ptr<SBuffer> relayBufferState = GetSBuffer(dstKmNodeId, "enc");
      NS_ASSERT(relayBufferState);

      Ptr<QBuffer> feederQBuffer = GetQBuffer(nextHop);
      NS_ASSERT(feederQBuffer);

      ///
      const uint32_t relayBitsNowA14 = relayBufferState->GetBitCount();
      const bool relayEmergencyNowA14 = (relayBitsNowA14 < 2 * keySizeBits);

      auto& emergencyStreak = m_relayEmergencyStreakByDst[dstKmNodeId];

      if (relayEmergencyNowA14 && ie->second->GetState() != 0)
      {
        if (emergencyStreak < m_relayEmergencyStreakMin + 8)
        {
          emergencyStreak++;
        }
      }
      else
      {
        emergencyStreak = 0;
      }

      const bool serviceTrigger = (emergencyStreak >= m_relayEmergencyStreakMin);
      ///

            const uint32_t triggerBandBits =
      (m_relayBorrowTriggerBandBits > 0)
          ? m_relayBorrowTriggerBandBits
          : 0u;

      const uint32_t qLevelEpisode = feederQBuffer->GetBitCount();
      const uint32_t qThrEpisode   = feederQBuffer->GetMthr();

      auto spentIt = m_relayPulseSpentByNextHop.find(nextHop);
      const bool pulseSpent =
          (spentIt != m_relayPulseSpentByNextHop.end()) && spentIt->second;

      if (pulseSpent)
      {
        double ageSec = 1e9;

        auto lp = m_lastRelayPulseSecByNextHop.find(nextHop);
        if (lp != m_lastRelayPulseSecByNextHop.end())
        {
          ageSec = Simulator::Now().GetSeconds() - lp->second;
        }

        if (ageSec >= m_relayFeederBorrowCooldownSec)
        {
          m_relayPulseSpentByNextHop[nextHop] = false;

          if (m_enableRelayPreventivePreposition)
          {
            NS_LOG_UNCOND("[A16-PREPOSITION-REARM-TIME] kms=" << GetNode()->GetId()
                          << " nextHop=" << nextHop
                          << " qLevel=" << qLevelEpisode
                          << " qThr=" << qThrEpisode
                          << " ageSec=" << ageSec
                          << " cooldownSec=" << m_relayFeederBorrowCooldownSec);
          }
          else
          {
            NS_LOG_UNCOND("[A16-PULSE-REARM-TIME] kms=" << GetNode()->GetId()
                          << " nextHop=" << nextHop
                          << " qLevel=" << qLevelEpisode
                          << " qThr=" << qThrEpisode
                          << " ageSec=" << ageSec
                          << " cooldownSec=" << m_relayFeederBorrowCooldownSec);
          }
        }
      }

      /*const uint32_t rearmBandBits =
          (m_relayBorrowRearmBandBits > 0)
              ? m_relayBorrowRearmBandBits
              : ((m_relaySinglePulseCapBits > 0) ? m_relaySinglePulseCapBits : keySizeBits);

      const uint32_t qLevelEpisode     = feederQBuffer->GetBitCount();
      const uint32_t qThrEpisode       = feederQBuffer->GetMthr();
      const uint32_t activeQThrEpisode = GetRelayActiveThresholdBits(nextHop);

      auto spentIt = m_relayPulseSpentByNextHop.find(nextHop);
      const bool pulseSpent =
          (spentIt != m_relayPulseSpentByNextHop.end()) && spentIt->second;

      if (pulseSpent && qLevelEpisode >= (activeQThrEpisode + rearmBandBits))
      {
        m_relayPulseSpentByNextHop[nextHop] = false;

        uint32_t creditNowBits = 0;
        auto creditIt = m_relayEmergencyCreditBitsByNextHop.find(nextHop);
        if (creditIt != m_relayEmergencyCreditBitsByNextHop.end())
        {
          creditNowBits = creditIt->second;

          // Credit maž až při skutečném návratu nad base threshold + rearm band.
          if (qLevelEpisode >= (qThrEpisode + rearmBandBits))
          {
            m_relayEmergencyCreditBitsByNextHop.erase(creditIt);
            creditNowBits = 0;
          }
        }

        if (m_enableRelayPreventivePreposition)
        {
          NS_LOG_UNCOND("[A16-PREPOSITION-REARM] kms=" << GetNode()->GetId()
                        << " nextHop=" << nextHop
                        << " qLevel=" << qLevelEpisode
                        << " qThr=" << qThrEpisode
                        << " activeQThr=" << activeQThrEpisode
                        << " rearmBandBits=" << rearmBandBits
                        << " creditNowBits=" << creditNowBits);
        }
        else
        {
          NS_LOG_UNCOND("[A16-PULSE-REARM] kms=" << GetNode()->GetId()
                        << " nextHop=" << nextHop
                        << " qLevel=" << qLevelEpisode
                        << " qThr=" << qThrEpisode
                        << " activeQThr=" << activeQThrEpisode
                        << " rearmBandBits=" << rearmBandBits
                        << " creditNowBits=" << creditNowBits);
        }
      }*/

      //
      const uint32_t reserveBitsA15 =
      GetFixedWinnerFeederReserveBits(keySizeBits);

      const uint32_t prepositionPulseBits =
          (m_relaySinglePulseCapBits > 0)
              ? m_relaySinglePulseCapBits
              : reserveBitsA15;

      // A15.1:
      // nepoužívej úzké "protected headroom window", protože v praxi se tam
      // relay větev téměř nikdy nepotká s low feederem.
      // Chceme spouštět dřív: když feeder ještě není nulový, ale už je nízký,
      // a QBuffer je stále alespoň lehce nad thresholdem.
      const bool qAboveThreshold =
          (qLevelEpisode > qThrEpisode);

      const bool feederReadyLowButNonZero =
          (sBufferBits > 0) &&
          (sBufferBits <= prepositionPulseBits);

      const bool relayNeedsPreposition =
          (relayBufferState->GetBitCount() < relayBufferState->GetMthr());

      /*const bool prepositionEligible =
          m_enableRelayPreventivePreposition &&
          isFixedWinner &&
          !feederPrimaryOwner &&
          !localFillPending &&
          qAboveThreshold &&
          feederReadyLowButNonZero &&
          relayNeedsPreposition;*/

      const bool prepositionEligible =
        m_enableRelayPreventivePreposition &&
        isArbitrationWinner &&
        !feederPrimaryOwner &&
        !localFillPending &&
        qAboveThreshold &&
        feederReadyLowButNonZero &&
        relayNeedsPreposition;

      NS_LOG_UNCOND("[A15-CHECK] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " nextHop=" << nextHop
                    << " eligible=" << (prepositionEligible ? 1 : 0)
                    << " feederBits=" << sBufferBits
                    << " pulseBits=" << prepositionPulseBits
                    << " qLevel=" << qLevelEpisode
                    << " qThr=" << qThrEpisode
                    << " qAboveThreshold=" << (qAboveThreshold ? 1 : 0)
                    << " relayBits=" << relayBufferState->GetBitCount()
                    << " relayMthr=" << relayBufferState->GetMthr()
                    << " relayNeedsPreposition=" << (relayNeedsPreposition ? 1 : 0)
                    << " localFillPending=" << (localFillPending ? 1 : 0)
                    << " feederPrimaryOwner=" << (feederPrimaryOwner ? 1 : 0)
                    << " protectedDst=" << protectedWinnerDst
                    << " arbitrationDst=" << arbitrationWinnerDst
                    << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0));

      if (prepositionEligible)
      {
        const bool pulseEpisodeAvailable = !m_relayPulseSpentByNextHop[nextHop];

        bool ownerAssistPending = false;
        auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
        if (ap != m_relayOwnerAssistPendingByNextHop.end())
        {
          ownerAssistPending = ap->second.armed;
        }

        bool pulseCooldownOk = true;
        auto lp = m_lastRelayPulseSecByNextHop.find(nextHop);
        if (lp != m_lastRelayPulseSecByNextHop.end())
        {
          const double ageSec = Simulator::Now().GetSeconds() - lp->second;
          if (ageSec < m_relayFeederBorrowCooldownSec)
          {
            pulseCooldownOk = false;
          }
        }

        uint32_t assistBits = std::min(prepositionPulseBits, encDemand);
        assistBits -= (assistBits % keySizeBits);

        if (pulseEpisodeAvailable &&
            !ownerAssistPending &&
            pulseCooldownOk &&
            assistBits >= keySizeBits)
        {
          auto& pending = m_relayOwnerAssistPendingByNextHop[nextHop];
          pending.armed = true;
          pending.preposition = true;
          pending.relayDstKmNodeId = dstKmNodeId;
          pending.requestedBits = assistBits;
          pending.grantedBits = 0;

          NS_LOG_UNCOND("[A15-PREPOSITION-ARM] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " nextHop=" << nextHop
                        << " requestedBits=" << assistBits
                        << " feederBits=" << sBufferBits
                        << " qLevel=" << qLevelEpisode
                        << " qThr=" << qThrEpisode
                        << " pulseBits=" << prepositionPulseBits);

          SendRelayAssistRequest(nextHop, dstKmNodeId, assistBits, true);
        }
        else
        {
          const char* skipReason = "assist_bits_zero";
          if (ownerAssistPending)
          {
            skipReason = "assist_pending";
          }
          else if (!pulseEpisodeAvailable)
          {
            skipReason = "episode_spent";
          }
          else if (!pulseCooldownOk)
          {
            skipReason = "pulse_cooldown";
          }

          NS_LOG_UNCOND("[A15-PREPOSITION-SKIP] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " nextHop=" << nextHop
                        << " reason=" << skipReason
                        << " feederBits=" << sBufferBits
                        << " qLevel=" << qLevelEpisode
                        << " qThr=" << qThrEpisode
                        << " pulseBits=" << prepositionPulseBits
                        << " relayBits=" << relayBufferState->GetBitCount());
        }
      }
      //


    if (sBufferBits < keySizeBits)
    {
      const uint32_t qLevelBefore = feederQBuffer->GetBitCount();
      const uint32_t qThrBits = feederQBuffer->GetMthr();

      const uint32_t relayBitsNow = relayBufferState->GetBitCount();
      const bool relayEmergency = (relayBitsNow < 2 * keySizeBits);
      const bool pulseEpisodeAvailable = !m_relayPulseSpentByNextHop[nextHop];

      const uint32_t activeQThrBits = GetRelayActiveThresholdBits(nextHop);

      const bool tryOwnerAssist =
          m_enableEmergencyPulseBorrow &&
          !m_enableRelayPreventivePreposition &&
          isArbitrationWinner &&
          !localFillPending &&
          !feederPrimaryOwner &&
          (qLevelBefore <= (activeQThrBits + triggerBandBits)) &&
          relayEmergency &&
          serviceTrigger &&
          pulseEpisodeAvailable;

      if (tryOwnerAssist)
      {
        bool ownerAssistPending = false;
        auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
        if (ap != m_relayOwnerAssistPendingByNextHop.end())
        {
          ownerAssistPending = ap->second.armed;
        }

        bool pulseCooldownOk = true;
        auto lp = m_lastRelayPulseSecByNextHop.find(nextHop);
        if (lp != m_lastRelayPulseSecByNextHop.end())
        {
          const double ageSec = Simulator::Now().GetSeconds() - lp->second;
          if (ageSec < m_relayFeederBorrowCooldownSec)
          {
            pulseCooldownOk = false;
          }
        }

        uint32_t assistBits =
            (m_relaySinglePulseCapBits > 0)
                ? m_relaySinglePulseCapBits
                : GetFixedWinnerFeederReserveBits(keySizeBits);

        assistBits = std::min(assistBits, encDemand);
        assistBits -= (assistBits % keySizeBits);

        if (!ownerAssistPending && pulseCooldownOk && assistBits >= keySizeBits)
        {
          auto& pending = m_relayOwnerAssistPendingByNextHop[nextHop];
          pending.armed = true;
          pending.relayDstKmNodeId = dstKmNodeId;
          pending.requestedBits = assistBits;
          pending.grantedBits = 0;

          NS_LOG_UNCOND("[A13-OWNER-ASSIST-PULSE] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " nextHop=" << nextHop
                        << " requestedBits=" << assistBits
                        << " qLevelBefore=" << qLevelBefore
                        << " qThrBits=" << qThrBits
                        << " feederBits=" << sBufferBits
                        << " pulseCooldownSec=" << m_relayFeederBorrowCooldownSec
                        << " emergencyStreak=" << emergencyStreak
                        << " streakMin=" << m_relayEmergencyStreakMin
                        << " protectedDst=" << protectedWinnerDst);

          SendRelayAssistRequest(nextHop, dstKmNodeId, assistBits);
        }
        else
        {
          const char* skipReason = "assist_bits_zero";
          if (ownerAssistPending)
          {
            skipReason = "assist_pending";
          }
          else if (!pulseEpisodeAvailable)
          {
            skipReason = "episode_spent";
          }
          else if (!pulseCooldownOk)
          {
            skipReason = "pulse_cooldown";
          }

          NS_LOG_UNCOND("[A13-OWNER-ASSIST-SKIP] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " nextHop=" << nextHop
                        << " reason=" << skipReason
                        << " encDemand=" << encDemand
                        << " feederBits=" << sBufferBits
                        << " qLevelBefore=" << qLevelBefore
                        << " qThrBits=" << qThrBits
                        << " pulseCooldownSec=" << m_relayFeederBorrowCooldownSec
                        << " emergencyStreak=" << emergencyStreak
                        << " streakMin=" << m_relayEmergencyStreakMin);
        }

        NS_LOG_UNCOND("[A13-BORROW-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=non_primary_owner_guard"
                      << " feederPrimaryOwner=0"
                      << " ownerAssistPending=" << (ownerAssistPending ? 1 : 0)
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits
                      << " encDemand=" << encDemand
                      << " feederBits=" << sBufferBits);
        return;
      }

      /*const bool allowTicketBorrowFromEmptyFeeder =
          m_enablePeriodicRelayBorrowTicket &&
          isArbitrationWinner &&
          !localFillPending &&
          (qLevelBefore <= qThrBits);

      if (allowTicketBorrowFromEmptyFeeder)
      {
        NS_LOG_UNCOND("[A18-TICKET-EMPTY-FEEDER-PASS] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " feederBits=" << sBufferBits
                      << " keySizeBits=" << keySizeBits
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits
                      << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
                      << " localFillPending=" << (localFillPending ? 1 : 0));
      }
      else
      {
        NS_LOG_UNCOND("[A11-RELAY-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=feeder_empty_wait_fill"
                      << " feederBits=" << sBufferBits
                      << " keySizeBits=" << keySizeBits
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits
                      << " feederPrimaryOwner=" << (feederPrimaryOwner ? 1 : 0));
        return;
      }*/
      const uint32_t a20AutoTriggerBandBitsEmpty =
        (m_relayBorrowBatchCapBits > 0)
        ? (3u * m_relayBorrowBatchCapBits)
        : (3u * keySizeBits);

      uint32_t a20TriggerBandBitsEmpty =
          (m_relayBorrowTriggerBandBits > 0)
              ? m_relayBorrowTriggerBandBits
              : a20AutoTriggerBandBitsEmpty;

      a20TriggerBandBitsEmpty -= (a20TriggerBandBitsEmpty % keySizeBits);
      if (a20TriggerBandBitsEmpty < keySizeBits)
      {
        a20TriggerBandBitsEmpty = keySizeBits;
      }

      const uint32_t qA20TriggerCeilEmpty =
          (qThrBits > (std::numeric_limits<uint32_t>::max() - a20TriggerBandBitsEmpty))
              ? std::numeric_limits<uint32_t>::max()
              : (qThrBits + a20TriggerBandBitsEmpty);

      const bool qNearA20ThresholdEmpty =
          (qLevelBefore <= qA20TriggerCeilEmpty);

      const bool wouldCrossThresholdByOneKeyEmpty =
          (qLevelBefore >= keySizeBits) &&
          ((qLevelBefore - keySizeBits) < qThrBits);

      const uint32_t demandEdgeBitsEmpty =
          (effectiveDemand >= keySizeBits) ? effectiveDemand : keySizeBits;

      const bool wouldCrossThresholdByDemandEmpty =
          (qLevelBefore >= demandEdgeBitsEmpty) &&
          ((qLevelBefore - demandEdgeBitsEmpty) < qThrBits);

      const bool a20ThresholdEdgeEmpty =
          qNearA20ThresholdEmpty ||
          wouldCrossThresholdByOneKeyEmpty ||
          wouldCrossThresholdByDemandEmpty;

      const uint32_t activeTicketDstEmpty =
          PeekActiveRelayBorrowTicketForNextHop(nextHop);

      const uint32_t pathTicketRemainingBitsEmpty =
          PeekRelayPathTicketRemainingBits(dstKmNodeId);

      const bool hasA20TicketForThisFlowEmpty =
          (activeTicketDstEmpty == dstKmNodeId) ||
          (pathTicketRemainingBitsEmpty >= keySizeBits);

      const bool allowTicketBorrowFromEmptyFeeder =
          m_enablePeriodicRelayBorrowTicket &&
          isArbitrationWinner &&
          !localFillPending &&
          a20ThresholdEdgeEmpty &&
          hasA20TicketForThisFlowEmpty;
      ////////////////////

      if (allowTicketBorrowFromEmptyFeeder)
      {
        NS_LOG_UNCOND("[A18-TICKET-EMPTY-FEEDER-PASS] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " feederBits=" << sBufferBits
                      << " keySizeBits=" << keySizeBits
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits
                      << " a20TriggerBandBits=" << a20TriggerBandBitsEmpty
                      << " qA20TriggerCeil=" << qA20TriggerCeilEmpty
                      << " qNearA20Threshold=" << (qNearA20ThresholdEmpty ? 1 : 0)
                      << " wouldCrossThresholdByOneKey=" << (wouldCrossThresholdByOneKeyEmpty ? 1 : 0)
                      << " wouldCrossThresholdByDemand=" << (wouldCrossThresholdByDemandEmpty ? 1 : 0)
                      << " a20ThresholdEdge=" << (a20ThresholdEdgeEmpty ? 1 : 0)
                      << " activeTicketDst=" << activeTicketDstEmpty
                      << " pathTicketRemainingBits=" << pathTicketRemainingBitsEmpty
                      << " hasA20TicketForThisFlow=" << (hasA20TicketForThisFlowEmpty ? 1 : 0)
                      << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
                      << " localFillPending=" << (localFillPending ? 1 : 0));
      }
      else
      {
        NS_LOG_UNCOND("[A11-RELAY-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=feeder_empty_wait_fill"
                      << " feederBits=" << sBufferBits
                      << " keySizeBits=" << keySizeBits
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits
                      << " wouldCrossThresholdByOneKey=" << (wouldCrossThresholdByOneKeyEmpty ? 1 : 0)
                      << " a20ThresholdEdge=" << (a20ThresholdEdgeEmpty ? 1 : 0)
                      << " activeTicketDst=" << activeTicketDstEmpty
                      << " pathTicketRemainingBits=" << pathTicketRemainingBitsEmpty
                      << " hasA20TicketForThisFlow=" << (hasA20TicketForThisFlowEmpty ? 1 : 0)
                      << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
                      << " localFillPending=" << (localFillPending ? 1 : 0)
                      << " feederPrimaryOwner=" << (feederPrimaryOwner ? 1 : 0));
        return;
      }

    }


if (effectiveDemand == 0)
{
  const uint32_t qLevelBefore = feederQBuffer->GetBitCount();
  const uint32_t qThrBits = feederQBuffer->GetMthr();
  const uint32_t relayFloorBits = feederQBuffer->GetRelayFeedFloorBits();
  const uint32_t qBorrowWindowBits = feederQBuffer->GetRelayBorrowWindowBits();
  const uint32_t belowThrBeforeBits =
      (qLevelBefore < qThrBits) ? (qThrBits - qLevelBefore) : 0u;

  // ------------------------------------------------------------
  // A12: controlled secondary sharing for non-winner flows
  // Only when reserve guard is the only blocker.
  // ------------------------------------------------------------
  /*const bool reserveGuardBlocked =
      (!isFixedWinner && protectedWinnerCanBorrow);*/

  /*const bool reserveGuardBlocked =
    (!isArbitrationWinner && protectedWinnerCanBorrow);*/

  const bool reserveGuardBlocked =
    (!winnerGateBlocked &&
     !isArbitrationWinner &&
     protectedWinnerCanBorrow);

  if (reserveGuardBlocked && m_enableA12SecondaryRelayShare)
  {
    bool ownerAssistPending = false;
    auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
    if (ap != m_relayOwnerAssistPendingByNextHop.end())
    {
      ownerAssistPending = ap->second.armed;
    }

    bool pendingBorrowFill = false;
    auto bp = m_pendingRelayBorrowFillByNextHop.find(nextHop);
    if (bp != m_pendingRelayBorrowFillByNextHop.end())
    {
      pendingBorrowFill = bp->second.armed;
    }

    bool cooldownOk = true;
    const double nowSec = Simulator::Now().GetSeconds();
    auto cd = m_lastA12SecondaryShareSecByNextHop.find(nextHop);
    if (cd != m_lastA12SecondaryShareSecByNextHop.end())
    {
      if ((nowSec - cd->second) < m_a12SecondaryShareCooldownSec)
      {
        cooldownOk = false;
      }
    }

    uint32_t shareBits = m_a12SecondaryShareBatchBits;
    shareBits -= (shareBits % keySizeBits);
    if (shareBits == 0)
    {
      shareBits = keySizeBits;
    }

    shareBits = std::min(shareBits, encDemand);
    shareBits = std::min(shareBits, sBufferBits);

    if (!localFillPending &&
        !ownerAssistPending &&
        !pendingBorrowFill &&
        cooldownOk &&
        shareBits >= keySizeBits)
    {
      effectiveDemand = shareBits;
      m_lastA12SecondaryShareSecByNextHop[nextHop] = nowSec;

      NS_LOG_UNCOND("[A12-SECONDARY-SHARE-GRANT] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " protectedDst=" << protectedWinnerDst
                    << " nextHop=" << nextHop
                    << " shareBits=" << shareBits
                    << " feederBits=" << sBufferBits
                    << " qLevelBefore=" << qLevelBefore
                    << " qThrBits=" << qThrBits
                    << " cooldownSec=" << m_a12SecondaryShareCooldownSec);
    }
    else
    {
      NS_LOG_UNCOND("[A12-SECONDARY-SHARE-SKIP] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " protectedDst=" << protectedWinnerDst
                    << " nextHop=" << nextHop
                    << " reason="
                    << (localFillPending ? "local_fill_pending" :
                        ownerAssistPending ? "owner_assist_pending" :
                        pendingBorrowFill ? "pending_borrow_fill" :
                        cooldownOk ? "share_bits_zero" : "cooldown")
                    << " feederBits=" << sBufferBits
                    << " encDemand=" << encDemand);
    }
  }

  if (effectiveDemand == 0)
  {
    const char* skipReason = "no_available_bits";

    if (localFillPending)
    {
      skipReason = "waiting_local_fill";
    }
    /*else if (!isFixedWinner && protectedWinnerCanBorrow)
    {
      skipReason = "reserve_guard_blocked";
    }*/

    /*else if (!isArbitrationWinner && protectedWinnerCanBorrow)
    {
      skipReason = "reserve_guard_blocked";
    }*/

    else if (winnerGateBlocked)
    {
      skipReason = "winner_gate_blocked";
    }
    else if (!isArbitrationWinner && protectedWinnerCanBorrow)
    {
      skipReason = "reserve_guard_blocked";
    }


      const uint32_t relayBitsNow = relayBufferState->GetBitCount();
      const bool relayEmergency = (relayBitsNow < 2 * keySizeBits);
      const bool pulseEpisodeAvailable = !m_relayPulseSpentByNextHop[nextHop];

      const uint32_t activeQThrBits = GetRelayActiveThresholdBits(nextHop);


    /*const bool tryBelowThrBorrow =
    (
      m_enableEmergencyPulseBorrow &&
      !m_enableRelayPreventivePreposition &&
      isArbitrationWinner &&
      !localFillPending &&
      (qLevelBefore <= (qThrBits + triggerBandBits)) &&
      relayEmergency &&
      pulseEpisodeAvailable
    )
    ||
    (
      m_enablePeriodicRelayBorrowTicket &&
      isArbitrationWinner &&
      !localFillPending &&
      (qLevelBefore <= qThrBits)
    );*/

    const uint32_t a20AutoTriggerBandBits =
    (m_relayBorrowBatchCapBits > 0)
        ? (3u * m_relayBorrowBatchCapBits)
        : (3u * keySizeBits);

    uint32_t a20TriggerBandBits =
        (m_relayBorrowTriggerBandBits > 0)
            ? m_relayBorrowTriggerBandBits
            : a20AutoTriggerBandBits;

    a20TriggerBandBits -= (a20TriggerBandBits % keySizeBits);
    if (a20TriggerBandBits < keySizeBits)
    {
      a20TriggerBandBits = keySizeBits;
    }

      const uint32_t qA20TriggerCeil =
          (qThrBits > (std::numeric_limits<uint32_t>::max() - a20TriggerBandBits))
              ? std::numeric_limits<uint32_t>::max()
              : (qThrBits + a20TriggerBandBits);

      const bool qNearA20Threshold =
          (qLevelBefore <= qA20TriggerCeil);

      const bool wouldCrossThresholdByOneKey =
          (qLevelBefore >= keySizeBits) &&
          ((qLevelBefore - keySizeBits) < qThrBits);

      const uint32_t demandEdgeBits =
          (effectiveDemand >= keySizeBits) ? effectiveDemand : keySizeBits;

      const bool wouldCrossThresholdByDemand =
          (qLevelBefore >= demandEdgeBits) &&
          ((qLevelBefore - demandEdgeBits) < qThrBits);

      const bool a20ThresholdEdge =
          qNearA20Threshold ||
          wouldCrossThresholdByOneKey ||
          wouldCrossThresholdByDemand;

      const bool emergencyThresholdEdge =
          (qLevelBefore <= (qThrBits + triggerBandBits)) ||
          wouldCrossThresholdByOneKey ||
          wouldCrossThresholdByDemand;

      const uint32_t activeTicketDst =
          PeekActiveRelayBorrowTicketForNextHop(nextHop);

      const uint32_t pathTicketRemainingBits =
          PeekRelayPathTicketRemainingBits(dstKmNodeId);

      const bool hasA20TicketForThisFlow =
          (activeTicketDst == dstKmNodeId) ||
          (pathTicketRemainingBits >= keySizeBits);

      const bool tryBelowThrBorrow =
      (
        m_enableEmergencyPulseBorrow &&
        !m_enableRelayPreventivePreposition &&
        isArbitrationWinner &&
        !localFillPending &&
        emergencyThresholdEdge &&
        relayEmergency &&
        pulseEpisodeAvailable
      )
      ||
      (
        m_enablePeriodicRelayBorrowTicket &&
        isArbitrationWinner &&
        !localFillPending &&
        a20ThresholdEdge &&
        hasA20TicketForThisFlow
      );
          

    if (tryBelowThrBorrow)
    {
      //
      if (!feederPrimaryOwner)
      {
        /*const bool ownerSideBelowThrBorrow =
            isArbitrationWinner &&
            !localFillPending &&
            (qLevelBefore <= qThrBits);*/

                  const bool ownerSideBelowThrBorrow =
            isArbitrationWinner &&
            !localFillPending &&
            a20ThresholdEdge &&
            hasA20TicketForThisFlow;

        bool ownerAssistPending = false;
        auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
        if (ap != m_relayOwnerAssistPendingByNextHop.end())
        {
          ownerAssistPending = ap->second.armed;
        }

        const double nowSec = Simulator::Now().GetSeconds();

        bool pulseCooldownOk = true;
        auto lp = m_lastRelayPulseSecByNextHop.find(nextHop);
        if (lp != m_lastRelayPulseSecByNextHop.end())
        {
          if ((nowSec - lp->second) < m_relayFeederBorrowCooldownSec)
          {
            pulseCooldownOk = false;
          }
        }

        uint32_t assistBits = 0;

        if (ownerSideBelowThrBorrow)
        {
          assistBits =
              GetRelayAllocatedBorrowBits(dstKmNodeId,
                                          nextHop,
                                          keySizeBits,
                                          encDemand);
        }
        else
        {
          assistBits =
              (m_relaySinglePulseCapBits > 0)
                  ? m_relaySinglePulseCapBits
                  : GetFixedWinnerFeederReserveBits(keySizeBits);

          assistBits = std::min(assistBits, encDemand);
          assistBits -= (assistBits % keySizeBits);
        }

        const uint32_t localPathRemainingBits =
            PeekRelayPathTicketRemainingBits(dstKmNodeId);

        const bool pathTxnHolder =
            m_enableRelayPathTargetPropagation &&
            IsRelayPathTxnHolder(dstKmNodeId);

        const bool pathTxnContinuation =
            pathTxnHolder &&
            (localPathRemainingBits >= keySizeBits);

        const bool pathTxnActiveButNotReady =
            m_enableRelayPathTargetPropagation &&
            HasRelayPathTxn(dstKmNodeId) &&
            !pathTxnContinuation;

        if (pathTxnContinuation)
        {
          assistBits = std::min(assistBits, localPathRemainingBits);
          assistBits -= (assistBits % keySizeBits);

          if (assistBits == 0 && localPathRemainingBits >= keySizeBits)
          {
            assistBits = keySizeBits;
          }
        }

        const bool assistWindowOk =
            pathTxnContinuation ||
            ownerSideBelowThrBorrow ||
            (pulseCooldownOk && pulseEpisodeAvailable);

        if (!ownerAssistPending &&
            !pathTxnActiveButNotReady &&
            assistWindowOk &&
            assistBits >= keySizeBits)
        {
          auto& pending = m_relayOwnerAssistPendingByNextHop[nextHop];
          pending.armed = true;
          pending.relayDstKmNodeId = dstKmNodeId;
          pending.requestedBits = assistBits;
          pending.grantedBits = 0;
          pending.preposition = false;

          if (ownerSideBelowThrBorrow)
          {
            NS_LOG_UNCOND("[A18-OWNER-SIDE-REQ] kms=" << GetNode()->GetId()
              << " relayDst=" << dstKmNodeId
              << " nextHop=" << nextHop
              << " requestedBits=" << assistBits
              << " qLevelBefore=" << qLevelBefore
              << " qThrBits=" << qThrBits
              << " a20TriggerBandBits=" << a20TriggerBandBits
              << " qA20TriggerCeil=" << qA20TriggerCeil
              << " qNearA20Threshold=" << (qNearA20Threshold ? 1 : 0)
              << " wouldCrossThresholdByOneKey=" << (wouldCrossThresholdByOneKey ? 1 : 0)
              << " wouldCrossThresholdByDemand=" << (wouldCrossThresholdByDemand ? 1 : 0)
              << " a20ThresholdEdge=" << (a20ThresholdEdge ? 1 : 0)
              << " activeTicketDst=" << activeTicketDst
              << " pathTicketRemainingBits=" << pathTicketRemainingBits
              << " hasA20TicketForThisFlow=" << (hasA20TicketForThisFlow ? 1 : 0)
              << " feederBits=" << sBufferBits
              << " encDemand=" << encDemand
              << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
              << " pathTxnHolder=" << (pathTxnHolder ? 1 : 0)
              << " localPathRemainingBits=" << localPathRemainingBits);
          }
          else
          {
            NS_LOG_UNCOND("[A13-OWNER-ASSIST-PULSE] kms=" << GetNode()->GetId()
                          << " relayDst=" << dstKmNodeId
                          << " nextHop=" << nextHop
                          << " requestedBits=" << assistBits
                          << " qLevelBefore=" << qLevelBefore
                          << " qThrBits=" << qThrBits
                          << " feederBits=" << sBufferBits
                          << " pulseCooldownSec=" << m_relayFeederBorrowCooldownSec);
          }

          SendRelayAssistRequest(nextHop, dstKmNodeId, assistBits, false);
        }
        else
        {
          const char* skipReason = "assist_bits_zero";

          if (ownerAssistPending)
          {
            skipReason = "assist_pending";
          }
          else if (pathTxnActiveButNotReady)
          {
            skipReason = "path_txn_active";
          }
          else if (ownerSideBelowThrBorrow)
          {
            skipReason = "owner_side_budget_zero_or_cooldown";
          }
          else if (!pulseEpisodeAvailable)
          {
            skipReason = "episode_spent";
          }
          else if (!pulseCooldownOk)
          {
            skipReason = "pulse_cooldown";
          }

          if (ownerSideBelowThrBorrow)
          {
            NS_LOG_UNCOND("[A18-OWNER-SIDE-SKIP] kms=" << GetNode()->GetId()
              << " relayDst=" << dstKmNodeId
              << " nextHop=" << nextHop
              << " reason=" << skipReason
              << " encDemand=" << encDemand
              << " requestedBits=" << assistBits
              << " feederBits=" << sBufferBits
              << " qLevelBefore=" << qLevelBefore
              << " qThrBits=" << qThrBits
              << " a20TriggerBandBits=" << a20TriggerBandBits
              << " qA20TriggerCeil=" << qA20TriggerCeil
              << " qNearA20Threshold=" << (qNearA20Threshold ? 1 : 0)
              << " wouldCrossThresholdByOneKey=" << (wouldCrossThresholdByOneKey ? 1 : 0)
              << " wouldCrossThresholdByDemand=" << (wouldCrossThresholdByDemand ? 1 : 0)
              << " a20ThresholdEdge=" << (a20ThresholdEdge ? 1 : 0)
              << " activeTicketDst=" << activeTicketDst
              << " pathTicketRemainingBits=" << pathTicketRemainingBits
              << " hasA20TicketForThisFlow=" << (hasA20TicketForThisFlow ? 1 : 0)
              << " isArbitrationWinner=" << (isArbitrationWinner ? 1 : 0)
              << " pathTxnActiveButNotReady=" << (pathTxnActiveButNotReady ? 1 : 0)
              << " pathTxnHolder=" << (pathTxnHolder ? 1 : 0)
              << " localPathRemainingBits=" << localPathRemainingBits);
          }
          else
          {
            NS_LOG_UNCOND("[A13-OWNER-ASSIST-SKIP] kms=" << GetNode()->GetId()
                          << " relayDst=" << dstKmNodeId
                          << " nextHop=" << nextHop
                          << " reason=" << skipReason
                          << " encDemand=" << encDemand
                          << " feederBits=" << sBufferBits
                          << " qLevelBefore=" << qLevelBefore
                          << " qThrBits=" << qThrBits
                          << " pulseCooldownSec=" << m_relayFeederBorrowCooldownSec
                          << " emergencyStreak=" << emergencyStreak
                          << " streakMin=" << m_relayEmergencyStreakMin);
          }
        }

        NS_LOG_UNCOND("[A11-BORROW-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=non_primary_owner_guard"
                      << " feederPrimaryOwner=0"
                      << " ownerAssistPending=" << (ownerAssistPending ? 1 : 0)
                      << " ownerSideBelowThrBorrow=" << (ownerSideBelowThrBorrow ? 1 : 0)
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits
                      << " encDemand=" << encDemand
                      << " requestedOwnerAssistBits=" << assistBits
                      << " feederBits=" << sBufferBits);
        return;
      }

      const bool relayCooldownOk = PassRelayBorrowCooldown(dstKmNodeId);
      const bool feederCooldownOk = PassRelayFeederCooldown(nextHop);

      if (!relayCooldownOk || !feederCooldownOk)
      {
        NS_LOG_UNCOND("[A11-BORROW-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=debug_attempt_cooldown"
                      << " relayCooldownOk=" << (relayCooldownOk ? 1 : 0)
                      << " feederCooldownOk=" << (feederCooldownOk ? 1 : 0)
                      << " relayCooldownSec=" << m_relayBorrowCooldownSec
                      << " feederCooldownSec=" << m_relayFeederBorrowCooldownSec);
        return;
      }

      const uint32_t feederNeedBits = encDemand;
      const uint32_t borrowBudgetBits =
          GetRelayBorrowBudgetBits(nextHop, keySizeBits);

      const uint32_t allocatedBorrowBits =
          GetRelayAllocatedBorrowBits(dstKmNodeId,
                                      nextHop,
                                      keySizeBits,
                                      feederNeedBits);

      NS_LOG_UNCOND("[A11-BORROW-CANDIDATE] kms=" << GetNode()->GetId()
          << " relayDst=" << dstKmNodeId
          << " nextHop=" << nextHop
          << " feederPrimaryOwner=" << (feederPrimaryOwner ? 1 : 0)
          << " encDemand=" << encDemand
          << " feederBitsBefore=" << sBufferBits
          << " qLevelBefore=" << qLevelBefore
          << " qThrBits=" << qThrBits
          << " relayFloorBits=" << relayFloorBits
          << " qBorrowWindowBits=" << qBorrowWindowBits
          << " borrowBudgetBits=" << borrowBudgetBits
          << " allocatedBorrowBits=" << allocatedBorrowBits);

    /*if (allocatedBorrowBits > 0)
      {
        FillResult borrowResult =
            Fill(nextHop,
                 "enc",
                 allocatedBorrowBits,
                 FillReason::RELAY_FEED);

        Ptr<SBuffer> feederLocalEnc = GetSBuffer(nextHop, "enc");
        NS_ASSERT(feederLocalEnc);

        const uint32_t qLevelAfterRequest = feederQBuffer->GetBitCount();
        const uint32_t feederReadyBitsNow =
            feederLocalEnc->GetDefaultKeyCount() * feederLocalEnc->GetKeySize();

        if (borrowResult.grantedBits > 0)
        {*/
       if (allocatedBorrowBits > 0)
      {
          // ------------------------------------------------------------
          // NEW: only one pending relay borrow fill may exist per nextHop.
          // Current accounting/commit path is keyed by nextHop, so allowing
          // multiple arms on the same feeder before the first one commits
          // causes pending state overwrite and mis-attribution of committed bits.
          // ------------------------------------------------------------
          auto itPendingBorrow = m_pendingRelayBorrowFillByNextHop.find(nextHop);
          if (itPendingBorrow != m_pendingRelayBorrowFillByNextHop.end() &&
              itPendingBorrow->second.armed)
          {
              NS_LOG_UNCOND("[A18-PENDING-BORROW-BLOCK] kms=" << GetNode()->GetId()
                            << " relayDst=" << dstKmNodeId
                            << " nextHop=" << nextHop
                            << " existingRelayDst=" << itPendingBorrow->second.relayDstKmNodeId
                            << " reason=pending_borrow_fill_already_armed");

              return;
          }

          FillResult borrowResult =
              Fill(nextHop,
                  "enc",
                  allocatedBorrowBits,
                  FillReason::RELAY_FEED);

          Ptr<SBuffer> feederLocalEnc = GetSBuffer(nextHop, "enc");
          NS_ASSERT(feederLocalEnc);

          const uint32_t qLevelAfterRequest = feederQBuffer->GetBitCount();
          const uint32_t feederReadyBitsNow =
              feederLocalEnc->GetDefaultKeyCount() * feederLocalEnc->GetKeySize();

        if (borrowResult.grantedBits > 0)
        {
        
          const double nowSec = Simulator::Now().GetSeconds();

          m_lastRelayBorrowSec[dstKmNodeId] = nowSec;
          m_lastFeederBorrowSec[nextHop] = nowSec;

          // Clean ticket mode:
          // the first successful borrow request consumes the ticket immediately.
          ConsumeRelayBorrowTicketForNextHop(nextHop, dstKmNodeId);

          PendingRelayBorrowFill pending;
          pending.armed = true;
          pending.relayDstKmNodeId = dstKmNodeId;
          pending.nextHop = nextHop;

          pending.feederBitsBefore = sBufferBits;
          pending.feederReadyBitsBefore = sBufferBits;
          pending.encDemand = encDemand;
          pending.feederNeedBits = feederNeedBits;

          pending.borrowBudgetBits = borrowBudgetBits;
          pending.allocatedBorrowBits = allocatedBorrowBits;
          pending.grantedBorrowBits = borrowResult.grantedBits;

          pending.reserveUsedBelowThrBits = borrowResult.reserveUsedBelowThrBits;
          pending.servedWhileBelowThrBits = borrowResult.servedWhileBelowThrBits;
          pending.nearFloorEvents = borrowResult.nearFloorEvents;
          pending.minRemainingAboveFloorBits = borrowResult.minRemainingAboveFloorBits;

          pending.qLevelBefore = qLevelBefore;
          pending.qThrBits = qThrBits;
          pending.relayFloorBits = relayFloorBits;
          pending.qBorrowWindowBits = qBorrowWindowBits;
          pending.belowThrBeforeBits = belowThrBeforeBits;

          pending.armedAtSec = nowSec;

          m_pendingRelayBorrowFillByNextHop[nextHop] = pending;

          NS_LOG_UNCOND("[A11-BORROW-ARM] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " nextHop=" << nextHop
                        << " grantedBorrowBits=" << borrowResult.grantedBits
                        << " qLevelAfterRequest=" << qLevelAfterRequest
                        << " feederReadyBitsNow=" << feederReadyBitsNow
                        << " relayCooldownUntil=" << (nowSec + m_relayBorrowCooldownSec)
                        << " feederCooldownUntil=" << (nowSec + m_relayFeederBorrowCooldownSec));
          if (dstKmNodeId == 19)
          {
            NS_LOG_UNCOND("[A17-FAR-HOP-ARM] t=" << Simulator::Now().GetSeconds()
                          << " kms=" << GetNode()->GetId()
                          << " nextHop=" << nextHop
                          << " relayDst=" << dstKmNodeId
                          << " grantedBorrowBits=" << borrowResult.grantedBits
                          << " qLevelAfterRequest=" << qLevelAfterRequest
                          << " feederReadyBitsNow=" << feederReadyBitsNow
                          << " relayCooldownUntil=" << (nowSec + m_relayBorrowCooldownSec)
                          << " feederCooldownUntil=" << (nowSec + m_relayFeederBorrowCooldownSec));
          }

          return;
        }

        NS_LOG_UNCOND("[A11-BORROW-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=zero_granted_bits_from_fill"
                      << " allocatedBorrowBits=" << allocatedBorrowBits
                      << " qLevelBefore=" << qLevelBefore
                      << " qLevelAfterRequest=" << qLevelAfterRequest);
      }
      else
      {
        AppendRelayBorrowTrace(
            GetNode()->GetId(),
            dstKmNodeId,
            nextHop,
            m_relayBorrowPolicyRaw,
            sBufferBits,
            encDemand,
            feederNeedBits,
            borrowBudgetBits,
            0,
            0,
            sBufferBits,
            qLevelBefore,
            qLevelBefore,
            qThrBits,
            relayFloorBits,
            qBorrowWindowBits,
            belowThrBeforeBits,
            belowThrBeforeBits,
            0,
            0,
            0,
            0);

        NS_LOG_UNCOND("[A11-BORROW-SKIP] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=budget_zero_or_cooldown"
                      << " borrowBudgetBits=" << borrowBudgetBits
                      << " allocatedBorrowBits=" << allocatedBorrowBits
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits);
      }
    }

    NS_LOG_UNCOND("[A11-RELAY-SKIP] kms=" << GetNode()->GetId()
                  << " relayDst=" << dstKmNodeId
                  << " nextHop=" << nextHop
                  << " reason=" << skipReason
                  << " encDemand=" << encDemand
                  << " feederBits=" << sBufferBits
                  << " availableBitsForThisFlow=" << availableBitsForThisFlow);
    return;
  }
}


      // Early anti-reentry guard:
      // do not enter Relay() again if this RELAY_SBUFFER already has an active relay transaction.
      if (relayBufferState->IsRelayActive())
      {
        NS_LOG_UNCOND("[A11-RELAY-SKIP-EARLY] kms=" << GetNode()->GetId()
                      << " relayDst=" << dstKmNodeId
                      << " nextHop=" << nextHop
                      << " reason=relay_active_precheck"
                      << " encDemand=" << encDemand
                      << " effectiveDemand=" << effectiveDemand
                      << " feederBits=" << sBufferBits
                      << " availableBitsForThisFlow=" << availableBitsForThisFlow);
        return;
      }

      
      NS_LOG_UNCOND("[A11-RELAY-DISPATCH] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " nextHop=" << nextHop
                    << " amount=" << effectiveDemand);

      Relay(dstKmNodeId, effectiveDemand, 0);
    }
    else
    {
      NS_LOG_FUNCTION(this << "RELAY_SBUFFER" << dstKmNodeId << "is in READY state!");
    }
  }

  ///puvodni
  /*else if(ie->second->GetType() == SBuffer::Type::RELAY_SBUFFER)
  { // RELAY_SBUFFER

    NS_LOG_FUNCTION(this << "Checking SBuffer::Type::RELAY_SBUFFER");

    uint32_t encState = ie->second->GetState();
    NS_LOG_FUNCTION(this << "RELAY_SBUFFER::State" << encState);

    if (encState)
    {
      QKDLocationRegisterEntry conn = GetController()->GetRoute(dstKmNodeId);
      uint32_t nextHop = conn.GetNextHop();

      uint32_t encDemand = ie->second->GetMmax() - ie->second->GetBitCount();

      Ptr<SBuffer> sBuffer = GetSBuffer(nextHop, "enc");
      NS_ASSERT(sBuffer);

      uint32_t sBufferBits = sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize();
      const uint32_t keySizeBits = ie->second->GetKeySize();

      // Keep original baseline batching limit
      if (20 * keySizeBits < encDemand)
      {
        encDemand = 20 * keySizeBits;
      }

      // ------------------------------------------------------------
      // A11 minimal bonus:
      // same baseline relay path as A0, but once per cooldown interval
      // add a small extra demand only for one selected relay destination.
      // ------------------------------------------------------------
      uint32_t effectiveDemand = encDemand;

      const bool bonusEnabled =
          m_enableRelayFixedWinnerDebug &&
          (m_relayFixedWinnerDst != 0) &&
          (dstKmNodeId == m_relayFixedWinnerDst) &&
          PassRelayBorrowCooldown(dstKmNodeId);

      if (bonusEnabled)
      {
        uint32_t bonusBits =
            (m_relayBorrowBatchCapBits > 0)
                ? m_relayBorrowBatchCapBits
                : (8u * keySizeBits);

        bonusBits -= (bonusBits % keySizeBits);

        if (bonusBits >= keySizeBits)
        {
          effectiveDemand += bonusBits;
          m_lastRelayBorrowSec[dstKmNodeId] = Simulator::Now().GetSeconds();

          NS_LOG_UNCOND("[A11-DEMAND-BONUS] kms=" << GetNode()->GetId()
                        << " relayDst=" << dstKmNodeId
                        << " nextHop=" << nextHop
                        << " encDemand=" << encDemand
                        << " bonusBits=" << bonusBits
                        << " effectiveDemand=" << effectiveDemand
                        << " cooldownSec=" << m_relayBorrowCooldownSec);
        }
      }

      // Final amount still cannot exceed what is currently READY in feeder LOCAL_SBUFFER
      if (effectiveDemand > sBufferBits)
      {
        effectiveDemand = sBufferBits;
      }

      NS_LOG_FUNCTION(this << "encDemand=" << encDemand
                          << " effectiveDemand=" << effectiveDemand
                          << " keySize=" << keySizeBits
                          << " sBufferBits=" << sBufferBits);

      Relay(dstKmNodeId, effectiveDemand, 0);
    }
    else
    {
      NS_LOG_FUNCTION(this << "RELAY_SBUFFER" << dstKmNodeId << "is in READY state!");
    }
  }*/
  

  //17.3.
  /*else if(ie->second->GetType() == SBuffer::Type::RELAY_SBUFFER)
  { //RELAY_SBUFFER

    NS_LOG_FUNCTION(this << "Checking SBuffer::Type::RELAY_SBUFFER");

    uint32_t encState = ie->second->GetState(); //Check s-buffer state
    NS_LOG_FUNCTION(this << "RELAY_SBUFFER::State" << encState); //testing
    if(encState)
    { //Triger relay to fill
      QKDLocationRegisterEntry conn = GetController()->GetRoute(dstKmNodeId); //Get route information
      uint32_t nextHop = conn.GetNextHop(); //Identify LOCAL_SBUFFER accessed for relay purposes
      uint32_t encDemand = ie->second->GetMmax() - ie->second->GetBitCount(); //This is desired amount to relay!

      NS_LOG_FUNCTION(this << "33333:" << nextHop << encDemand);

      Ptr<SBuffer> sBuffer = GetSBuffer(nextHop, "enc");  //@todo id1125
      NS_ASSERT(sBuffer);

      uint32_t sBufferBits = sBuffer->GetDefaultKeyCount()*sBuffer->GetKeySize(); //Available amount of key material in LOCAL_SBUFFER

      NS_LOG_FUNCTION(this << "How many keys in S-Buffer" << sBuffer->GetSKeyCount()
                           << "Hot many bits in S-Buffer" << sBufferBits);

      if(20*ie->second->GetKeySize() < encDemand)
          encDemand = 20*ie->second->GetKeySize(); 

      if(encDemand > sBufferBits)
          encDemand = sBufferBits; //Assign all available key material from q-buffer

      NS_LOG_FUNCTION(this << "encDemand:" << encDemand << "KeySize: " << ie->second->GetKeySize() << "sBufferBits:" << sBufferBits);

      Relay(dstKmNodeId, encDemand,0);

    }else
      NS_LOG_FUNCTION(this << "RELAY_SBUFFER" << dstKmNodeId << "is in READY state!");
  }*/
  /* 9.4. A11 - nefungovalo
  else if(ie->second->GetType() == SBuffer::Type::RELAY_SBUFFER)
  { //RELAY_SBUFFER

    NS_LOG_FUNCTION(this << "Checking SBuffer::Type::RELAY_SBUFFER");

    uint32_t encState = ie->second->GetState(); //Check s-buffer state
    NS_LOG_FUNCTION(this << "RELAY_SBUFFER::State" << encState); //testing
    if(encState)
    { // Trigger relay to fill
      if (m_enableRelayFlowDebt)
      {
        UpdateRelayFlowDebt(dstKmNodeId);
      }

    QKDLocationRegisterEntry conn = GetController()->GetRoute(dstKmNodeId); //Get route information
    uint32_t nextHop = conn.GetNextHop(); // LOCAL_SBUFFER used as feeder for relay

    uint32_t encDemand = ie->second->GetMmax() - ie->second->GetBitCount(); // desired relay amount

      NS_LOG_FUNCTION(this << "RELAY nextHop=" << nextHop << " encDemand=" << encDemand);

      Ptr<SBuffer> feederBuffer = GetSBuffer(nextHop, "enc");
      NS_ASSERT(feederBuffer);

      Ptr<QBuffer> feederQBuffer = GetQBuffer(nextHop);
      NS_ASSERT(feederQBuffer);

      uint32_t feederBits = feederBuffer->GetDefaultKeyCount() * feederBuffer->GetKeySize();

      NS_LOG_FUNCTION(this << "Relay feeder LOCAL_SBUFFER has default keys="
                          << feederBuffer->GetDefaultKeyCount()
                          << " bits=" << feederBits);

      // Keep the original batching limit
      if (20 * ie->second->GetKeySize() < encDemand)
          encDemand = 20 * ie->second->GetKeySize();

      // Simplified A0/A9-hybrid:
      // above threshold keep behaviour close to A0,
      // below threshold allow borrowing only for the locally selected winner branch.
      // For this simplified version do not inject path urgency into RELAY signalling.
      const uint32_t relayPathShortfallBits = 0u;

      const uint32_t keyBits = feederBuffer->GetKeySize();

    uint32_t effectiveDemand = encDemand;

    const bool periodicBonusMode =
    (m_enableRelayFixedWinnerDebug && m_relayFixedWinnerDst != 0);

    const bool isPeriodicBonusBranch =
    periodicBonusMode && (dstKmNodeId == m_relayFixedWinnerDst);

    if (isPeriodicBonusBranch && PassRelayBorrowCooldown(dstKmNodeId))
    {
        const uint32_t qLevelNow = feederQBuffer->GetBitCount();
        const uint32_t qThrNow   = feederQBuffer->GetMthr();

        uint32_t bonusBits =
            (m_relayBorrowBatchCapBits > 0)
                ? m_relayBorrowBatchCapBits
                : (8u * keyBits);

        bonusBits -= (bonusBits % keyBits);

        if (bonusBits >= keyBits)
        {
            if (qLevelNow > qThrNow)
            {
                // Above threshold: normal A0 demand + extra bonus.
                effectiveDemand = encDemand + bonusBits;

                NS_LOG_UNCOND("[A11-DEMAND-BONUS-ABOVE-THR] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " nextHop=" << nextHop
                    << " encDemand=" << encDemand
                    << " bonusBits=" << bonusBits
                    << " effectiveDemand=" << effectiveDemand
                    << " qLevel=" << qLevelNow
                    << " qThr=" << qThrNow
                    << " cooldownSec=" << m_relayBorrowCooldownSec);
            }
            else
            {
                // At/below threshold: allow ONLY the extra dose, not full demand growth.
                effectiveDemand = encDemand + bonusBits;

                NS_LOG_UNCOND("[A11-DEMAND-BONUS-BELOW-THR] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " nextHop=" << nextHop
                    << " encDemand=" << encDemand
                    << " bonusBits=" << bonusBits
                    << " effectiveDemand=" << effectiveDemand
                    << " qLevel=" << qLevelNow
                    << " qThr=" << qThrNow
                    << " cooldownSec=" << m_relayBorrowCooldownSec);
            }

            // Consume cooldown only when we actually arm a bonus window.
            m_lastRelayBorrowSec[dstKmNodeId] = Simulator::Now().GetSeconds();
        }
    }
    ////////////////

    // Final relay amount cannot exceed currently available feeder material
    if (effectiveDemand > feederBits)
    effectiveDemand = feederBits;

    const uint32_t relayScore =
        m_enableMultiDownstreamSelection
            ? GetRelaySelectionScoreBits(dstKmNodeId)
            : GetRelayDeficitBits(dstKmNodeId);

    NS_LOG_FUNCTION(this << "Final relay encDemand=" << encDemand
                    << " effectiveDemand=" << effectiveDemand
                    << " feederBits=" << feederBits
                    << " keySize=" << ie->second->GetKeySize()
                    << " relayScore=" << relayScore);

    //Relay(dstKmNodeId, encDemand);
    Relay(dstKmNodeId, effectiveDemand, relayPathShortfallBits);

    }else
      NS_LOG_FUNCTION(this << "RELAY_SBUFFER" << dstKmNodeId << "is in READY state!");

  }*/

}

void
QKDKeyManagerSystemApplication::Relay(uint32_t dstKmNodeId,
                                      uint32_t amount,
                                      uint32_t relayUrgencyBits)
{
  NS_LOG_FUNCTION(this << dstKmNodeId << amount);
  QKDLocationRegisterEntry conn = GetController()->GetRoute(dstKmNodeId); //Get connection details
  NS_LOG_FUNCTION(this << "NEXT HOP:" << conn.GetNextHop());

  if(amount == 0){
    NS_LOG_UNCOND("[A11-RELAY-SKIP] kms=" << GetNode()->GetId()
                  << " relayDst=" << dstKmNodeId
                  << " nextHop=" << conn.GetNextHop()
                  << " reason=amount_zero");

    NS_LOG_FUNCTION(this << "Source cannot perform relay due to the lack of key material!");
    return;
  }

  //QKDLocationRegisterEntry conn = GetController()->GetRoute(dstKmNodeId); //Get connection details
  Ptr<SBuffer> relayBuffer = m_keys_enc.find(dstKmNodeId)->second; //Get RELAY_SBUFFER
  NS_ASSERT(relayBuffer);
  if(relayBuffer->IsRelayActive())
  {
    NS_LOG_UNCOND("[A11-RELAY-SKIP] kms=" << GetNode()->GetId()
                  << " relayDst=" << dstKmNodeId
                  << " nextHop=" << conn.GetNextHop()
                  << " reason=relay_active");

    NS_LOG_FUNCTION(this << "RELAY ACTIVE");
    return;
  } else {
    relayBuffer->SetRelayState(true);
  }

  Ptr<SBuffer> localBuffer = m_keys_enc.find(conn.GetNextHop())->second; //Get LOCAL_SBUFFER
  NS_ASSERT(localBuffer);

  //Obtain necessary amount of keys from LOCAL_SBUFFER, Mark them as INIT, stored them in RELAY_SBUFFER
  //NOTE: Keys must be in default size! We now assume all Q(and S) buffers have same default key size!
  //      We will extend this with relay and skey_create combined!
  //      Greater the amount, greater the possibility of relay to fail!
  //      Similar to SECOQC -- use of TCP congestion -- we should implement
  //      incremental key relay until it failes, and then decrease it if it does!
  nlohmann::json relayPayload; //RELAY method payload -- This is RELAY-BEGIN
  std::vector<std::string> keyIds {};
  relayPayload["source_node_id"] = GetNode()->GetId(); //This KM node ID
  relayPayload["destination_node_id"] = conn.GetDestinationKmNodeId(); //Destination KM node ID
  relayPayload["encryption_type"] = "OTP"; //Only OTP is supported now

  relayPayload["relay_flow_id"] = dstKmNodeId;

  // IMPORTANT:
  // We keep the JSON field name "relay_debt_bits" only for compatibility with the
  // current parser and scripts, but its SEMANTICS is now:
  // "largest path-local shortfall seen so far", not debt.
  relayPayload["relay_debt_bits"] = relayUrgencyBits;

  NS_LOG_UNCOND("[URG-RELAY-REQ] kms=" << GetNode()->GetId()
  << " relayFlowId=" << dstKmNodeId
  << " dstNodeId=" << conn.GetDestinationKmNodeId()
  << " relayUrgencyBits=" << relayUrgencyBits
  << " amount=" << amount);

  while(true){
    Ptr<QKDKey> key = localBuffer->GetKey(relayBuffer->GetKeySize()); //Get key from sBuffer(key MUST be in default size!)
    NS_ASSERT(key);
    ///test 23.4.
    /*Ptr<QKDKey> key = localBuffer->GetKey(relayBuffer->GetKeySize());
    if (!key)
    {
      NS_LOG_UNCOND("[A11-DIRECT-RELAY-ABORT] kms=" << GetNode()->GetId()
                    << " relayDst=" << dstKmNodeId
                    << " nextHop=" << conn.GetNextHop()
                    << " amountRemaining=" << amount
                    << " reason=local_sbuffer_getkey_null");

      relayBuffer->SetRelayState(false);
      return;
    }*/
    ////////////////////////////////////////////////////////////////////////////////////////////////

    relayPayload["keys"].push_back({ {"key_ID", key->GetId()} }); //Add keyId object to JSON
    keyIds.push_back(key->GetId());
    NS_LOG_FUNCTION(this << "key state" << key->GetState());
    //First store the key to relay SBuffer and trigger QKDPlot (new key added)
    relayBuffer->StoreKey(key, true); //Store keys to RELAY_SBUFFER
    //Then mark the key as INIT and also trigger QKDPlot (key removed)
    relayBuffer->MarkKey(key->GetId(), QKDKey::INIT); //Keys are marked INIT until relay is completed!
    m_keyConsumedRelay(
      GetNode()->GetId(),
      GetNode()->GetId(),
      conn.GetNextHop(),
      key->GetSizeInBits()
    );
    if(key->GetSizeInBits() + relayBuffer->GetKeySize() > amount) //To be sure that we not exceed capacity of S-Buffer
      break;
    else
      amount -= key->GetSizeInBits();
  }

  if(GetNode()->GetId() > conn.GetNextHop()) //this is master KMS //if not master, the relay request will trigger check
    SBufferClientCheck(conn.GetNextHop()); //run sbuffer client check for LOCAL Sbuffer

  const uint32_t selectedWinnerDst =
      GetRelayArbitrationWinnerForNextHop(conn.GetNextHop());

  relayPayload["relay_selected_winner_dst"] = selectedWinnerDst;

  NS_LOG_UNCOND("[A18-REQ-WINNER-PROPAGATE] kms=" << GetNode()->GetId()
                << " nextHop=" << conn.GetNextHop()
                << " relayFlowId=" << dstKmNodeId
                << " selectedWinnerDst=" << selectedWinnerDst);

  Ipv4Address nextHopAddress = GetPeerKmAddress(conn.GetNextHop());
  std::string headerUri = "http://" + GetAddressString(nextHopAddress);
  headerUri += "/api/v1/keys/relay";

  std::string reqId {GenerateUUID()}; //HTTP request ID! Help parameter for simulation of proxies!
  headerUri += "/?req_id=/" + reqId; //We include our Request ID in URI. It helps map responses in chain of proxies.

  std::string msg = relayPayload.dump();

  //Create packet
  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", msg);
  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
   (uint8_t*)(hMessage).c_str(),
    hMessage.size()
  );
  NS_ASSERT(packet);

  CheckSocketsKMS( nextHopAddress ); //Check connection to peer KMS!
  Ptr<Socket> sendSocket = GetSendSocketKMS( nextHopAddress );
  NS_ASSERT(sendSocket);

  /**
   * Chain of responsibility pattern. HTTP chain of proxies!
   */
  HttpQuery query;
  query.req_id = reqId;
  query.method_type = RELAY_KEYS;
  query.peerNodeId = dstKmNodeId;
  query.prev_hop_id = GetNode()->GetId(); //Previous is ME, response reached ME!
  query.keyIds = keyIds;
  HttpProxyRequestAdd(query);

  sendSocket->Send(packet);
  NS_LOG_FUNCTION(this << "Packet sent" << conn.GetNextHop()
                        << packet->GetUid() << packet->GetSize());

}

QKDKeyManagerSystemApplication::FillResult
QKDKeyManagerSystemApplication::RelayDirectEmergency(uint32_t relayDstKmNodeId,
                                                     uint32_t nextHop,
                                                     uint32_t amount,
                                                     uint32_t relayUrgencyBits)
{
  NS_LOG_FUNCTION(this << relayDstKmNodeId << nextHop << amount << relayUrgencyBits);

  FillResult result;
  result.requestedBits = amount;
  result.minRemainingAboveFloorBits = std::numeric_limits<uint32_t>::max();

  if (amount == 0)
  {
    result.minRemainingAboveFloorBits = 0;
    return result;
  }

  QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDstKmNodeId);

  Ptr<SBuffer> relayBuffer = GetSBuffer(relayDstKmNodeId, "enc");
  NS_ASSERT(relayBuffer);

  if (relayBuffer->IsRelayActive())
  {
    result.minRemainingAboveFloorBits = 0;
    return result;
  }

  Ptr<QBuffer> qBuffer = GetQBuffer(nextHop);
  NS_ASSERT(qBuffer);

  const uint32_t relayKeySizeBits = relayBuffer->GetKeySize();

  relayBuffer->SetRelayState(true);

  nlohmann::json relayPayload;
  std::vector<std::string> keyIds {};

  relayPayload["source_node_id"]      = GetNode()->GetId();
  relayPayload["destination_node_id"] = conn.GetDestinationKmNodeId();
  relayPayload["encryption_type"]     = "OTP";
  relayPayload["relay_flow_id"]       = relayDstKmNodeId;
  relayPayload["relay_debt_bits"]     = relayUrgencyBits;

  while (true)
  {
    if (relayBuffer->GetBitCount() + relayBuffer->GetKeySize() > relayBuffer->GetMmax())
    {
      break;
    }

    if (amount < relayKeySizeBits)
    {
      break;
    }

    const uint32_t qBefore   = qBuffer->GetBitCount();
    const uint32_t qThrBits  = qBuffer->GetMthr();
    const uint32_t qFloorBits = qBuffer->GetRelayFeedFloorBits();

    Ptr<QKDKey> key = qBuffer->GetKey("", true, QBuffer::ServeReason::RELAY_FEED);
    if (!key)
    {
      break;
    }

    const uint32_t qAfter  = qBuffer->GetBitCount();
    const uint32_t keyBits = key->GetSizeInBits();

    result.grantedBits += keyBits;

    const uint32_t belowBeforeBits =
        (qBefore < qThrBits) ? (qThrBits - qBefore) : 0u;

    const uint32_t belowAfterBits =
        (qAfter < qThrBits) ? (qThrBits - qAfter) : 0u;

    const uint32_t reserveDeltaBits =
        (belowAfterBits > belowBeforeBits)
            ? (belowAfterBits - belowBeforeBits)
            : 0u;

    result.reserveUsedBelowThrBits += reserveDeltaBits;

    if (qBefore < qThrBits)
    {
      result.servedWhileBelowThrBits += keyBits;
    }

    const uint32_t remainingAboveFloorBits =
        (qAfter > qFloorBits) ? (qAfter - qFloorBits) : 0u;

    result.minRemainingAboveFloorBits =
        std::min(result.minRemainingAboveFloorBits, remainingAboveFloorBits);

    if (remainingAboveFloorBits <= keyBits)
    {
      result.nearFloorEvents += 1;
    }

    relayPayload["keys"].push_back({{"key_ID", key->GetId()}});
    keyIds.push_back(key->GetId());

    relayBuffer->StoreKey(key, true);
    relayBuffer->MarkKey(key->GetId(), QKDKey::INIT);

    m_keyConsumedRelay(
      GetNode()->GetId(),
      GetNode()->GetId(),
      nextHop,
      keyBits
    );

    if (keyBits > amount)
    {
      break;
    }
    else
    {
      amount -= keyBits;
    }
  }

  if (result.minRemainingAboveFloorBits == std::numeric_limits<uint32_t>::max())
  {
    result.minRemainingAboveFloorBits = 0;
  }

  if (keyIds.empty())
  {
    relayBuffer->SetRelayState(false);
    return result;
  }

  UpdateLinkState(nextHop);

  Ipv4Address nextHopAddress = GetPeerKmAddress(nextHop);
  std::string headerUri = "http://" + GetAddressString(nextHopAddress);
  headerUri += "/api/v1/keys/relay";

  std::string reqId {GenerateUUID()};
  headerUri += "/?req_id=/" + reqId;

  std::string msg = relayPayload.dump();

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", msg);
  std::string hMessage = httpMessage.ToString();

  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(nextHopAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(nextHopAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.req_id      = reqId;
  query.method_type = RELAY_KEYS;
  query.peerNodeId  = relayDstKmNodeId;
  query.prev_hop_id = GetNode()->GetId();
  query.keyIds      = keyIds;
  HttpProxyRequestAdd(query);

  sendSocket->Send(packet);

  NS_LOG_UNCOND("[A11-DIRECT-RELAY-REQ] kms=" << GetNode()->GetId()
      << " relayDst=" << relayDstKmNodeId
      << " nextHop=" << nextHop
      << " grantedBits=" << result.grantedBits
      << " keyCount=" << keyIds.size()
      << " qLevelAfter=" << qBuffer->GetBitCount());

  return result;
}

//17.3.
/*void
QKDKeyManagerSystemApplication::Fill(
  uint32_t dstKmNodeId,
  std::string direction,
  uint32_t amount
)*/

/*
void
QKDKeyManagerSystemApplication::Fill(
  uint32_t dstKmNodeId,
  std::string direction,
  uint32_t amount,
  FillReason reason
)
{
  NS_LOG_FUNCTION(this << dstKmNodeId << direction << amount);

  Ptr<SBuffer> sBuffer;
  if(direction == "enc" || direction == "dec"){
    sBuffer = GetSBuffer(dstKmNodeId, direction);
    NS_ASSERT(sBuffer);
  }else{
    auto it = m_associations004.find(direction);
    if(it == m_associations004.end())
      NS_FATAL_ERROR(this << "Unknown key stream session" << direction);

    sBuffer = it->second.stre_buffer;
  }

  //17.3.
  Ptr<QBuffer> qBuffer = GetQBuffer(dstKmNodeId);
  NS_ASSERT(qBuffer);

  QBuffer::ServeReason serveReason = QBuffer::ServeReason::LOCAL_FILL;
  if (reason == FillReason::RELAY_FEED)
  {
    serveReason = QBuffer::ServeReason::RELAY_FEED;
  }

  nlohmann::json fillPayload; //FILL method payload
  std::vector<std::string> keyIds;
  fillPayload["source_node_id"] = GetNode()->GetId(); //This KM node ID
  if(direction == "enc") //For the peer KM node, the s-buffer type is oposite!!!
    fillPayload["s_buffer_type"] = "dec"; //s-buffer type
  else if(direction == "dec")
    fillPayload["s_buffer_type"] = "enc";
  else{
    fillPayload["s_buffer_type"] = "stream";
    fillPayload["ksid"] = direction;
  }


  while(true)
  {
    if(
      sBuffer->GetBitCount() + sBuffer->GetKeySize() > sBuffer->GetMmax() && 
      fillPayload["s_buffer_type"] != "stream"
    ){ 
      //To be sure that we not exceed capacity of S-Buffer
      NS_LOG_FUNCTION(this << "To be sure that we not exceed capacity of S-Buffer!");
      break;
    }


    ////
    if (amount < sBuffer->GetKeySize())
    {
      NS_LOG_FUNCTION(this << "amount < sBuffer->GetKeySize()" << amount << sBuffer->GetKeySize());
      break;
    }

    //17.3
    // Pokus o odebrání klíče z Q-bufferu.
    //Ptr<QKDKey> key = qBuffer->GetKey(); // může vrátit nullptr, pokud je pod thresholdem

    ///
    // Pokus o odebrání klíče z Q-bufferu.
    // RELAY_FEED uses a softer QBuffer gate than LOCAL_FILL.
    Ptr<QKDKey> key = qBuffer->GetKey("", true, serveReason);
    //

    if (!key)
    {
      // Q-buffer odmítl vydat další klíč – je prázdný nebo by šel pod Mthr.
      NS_LOG_FUNCTION(this << "QBuffer did not provide key (empty or below threshold). "
                            << "Stopping FILL for dstKmNodeId=" << dstKmNodeId
                            << ", direction=" << direction
                            << ", remaining amount=" << amount);
      std::cout << this << "QBuffer did not provide key (empty or below threshold). "
                            << "Stopping FILL for dstKmNodeId=" << dstKmNodeId
                            << ", direction=" << direction
                            << ", remaining amount=" << amount << std::endl;                      
      break;   // vyskočí z while(true)
    }

    NS_LOG_FUNCTION(this << "We obtained random key from qBUFFER: " << key->GetId());
    //////////////

    fillPayload["keys"].push_back({ {"key_ID", key->GetId()} }); //Add keyId object to JSON
    keyIds.push_back(key->GetId()); 
    sBuffer->StoreKey(key, true);
    sBuffer->MarkKey(key->GetId(), QKDKey::INIT);

    if(key->GetSizeInBits() > amount)
    {
      NS_LOG_DEBUG(this << "Trying to FILL beyond buffer capacity! " << key->GetSizeInBits() << " / " << sBuffer->GetKeySize());
      //NS_FATAL_ERROR(this << "Trying to FILL beyond buffer capacity! " << key->GetSizeInBits() << " / " << sBuffer->GetKeySize());
      break;
    }
    else
      amount -= key->GetSizeInBits();
  }

  if(fillPayload["keys"].empty()) 
  {
    NS_LOG_FUNCTION(this << "fillPayload is EMPTY!");
    return;
  }

  UpdateLinkState(dstKmNodeId); //Only on fill update state down.

  Ipv4Address peerAddress = GetPeerKmAddress(dstKmNodeId);
  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/fill";

  std::string msg = fillPayload.dump();
  NS_LOG_FUNCTION(this << headerUri << msg);
  //Create packet
  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", msg);
  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
   (uint8_t*)(hMessage).c_str(),
    hMessage.size()
  );
  NS_ASSERT(packet);

  CheckSocketsKMS( peerAddress ); //Check connection to peer KMS!
  Ptr<Socket> sendSocket = GetSendSocketKMS( peerAddress );
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = FILL;
  query.peerNodeId = dstKmNodeId;
  query.sBuffer = direction;
  query.keyIds = keyIds;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);
  NS_LOG_FUNCTION(this << "Packet sent" << dstKmNodeId
                        << packet->GetUid() << packet->GetSize());

}*/

QKDKeyManagerSystemApplication::FillResult
QKDKeyManagerSystemApplication::Fill(
  uint32_t dstKmNodeId,
  std::string direction,
  uint32_t amount,
  FillReason reason
)
{
  NS_LOG_FUNCTION(this << dstKmNodeId << direction << amount);

  FillResult result;
  result.requestedBits = amount;
  result.minRemainingAboveFloorBits = std::numeric_limits<uint32_t>::max();

  Ptr<SBuffer> sBuffer;
  if (direction == "enc" || direction == "dec")
  {
    sBuffer = GetSBuffer(dstKmNodeId, direction);
    NS_ASSERT(sBuffer);
  }
  else
  {
    auto it = m_associations004.find(direction);
    if (it == m_associations004.end())
    {
      NS_FATAL_ERROR(this << "Unknown key stream session" << direction);
    }
    sBuffer = it->second.stre_buffer;
  }

  /*Ptr<QBuffer> qBuffer = GetQBuffer(dstKmNodeId);
  NS_ASSERT(qBuffer);

  QBuffer::ServeReason serveReason = QBuffer::ServeReason::LOCAL_FILL;
  if (reason == FillReason::RELAY_FEED)
  {
    serveReason = QBuffer::ServeReason::RELAY_FEED;
  }*/

  Ptr<QBuffer> qBuffer = GetQBuffer(dstKmNodeId);
  NS_ASSERT(qBuffer);

  /*QBuffer::ServeReason serveReason = QBuffer::ServeReason::LOCAL_FILL;
  if (reason == FillReason::RELAY_FEED)
  {
    serveReason = QBuffer::ServeReason::RELAY_FEED;
  }*/

  QBuffer::ServeReason serveReason = QBuffer::ServeReason::LOCAL_FILL;
  if (reason == FillReason::RELAY_FEED)
  {
    serveReason = QBuffer::ServeReason::RELAY_FEED;
  }
  else if (reason == FillReason::PREPOSITION_FEED)
  {
    serveReason = QBuffer::ServeReason::LOCAL_FILL;
  }

  // IMPORTANT DEBUG / SAFETY FIX:
  // RELAY_FEED cannot be initiated from the non-primary side of a link.
  // The original LOCAL_FILL design already assumes that only the primary KM
  // (higher node ID on the pair) decides when the link S-buffers are filled.
  // If we allow RELAY_FEED from the opposite side, we can pick key IDs that
  // the peer QBuffer does not know -> KEY_MISS on ProcessFillRequest().
  if (reason == FillReason::RELAY_FEED &&
      GetNode()->GetId() < dstKmNodeId)
  {
    FillResult blocked;
    blocked.requestedBits = amount;
    blocked.grantedBits = 0;

    NS_LOG_UNCOND("[A11-FILL-SKIP] kms=" << GetNode()->GetId()
                  << " dstKmNodeId=" << dstKmNodeId
                  << " direction=" << direction
                  << " reason=relay_feed_non_primary_owner"
                  << " amount=" << amount);

    return blocked;
  }

  nlohmann::json fillPayload;
  std::vector<std::string> keyIds;
  fillPayload["source_node_id"] = GetNode()->GetId();

  if (direction == "enc")
    fillPayload["s_buffer_type"] = "dec";
  else if (direction == "dec")
    fillPayload["s_buffer_type"] = "enc";
  else
  {
    fillPayload["s_buffer_type"] = "stream";
    fillPayload["ksid"] = direction;
  }

  /*
  fillPayload["fill_reason"] =
    (reason == FillReason::RELAY_FEED) ? "relay_feed" : "local_fill";
  */

  std::string fillReasonTag = "local_fill";
  if (reason == FillReason::RELAY_FEED)
  {
    fillReasonTag = "relay_feed";
  }
  else if (reason == FillReason::PREPOSITION_FEED)
  {
    fillReasonTag = "preposition_feed";
  }

  fillPayload["fill_reason"] = fillReasonTag;

  while (true)
  {
    if (sBuffer->GetBitCount() + sBuffer->GetKeySize() > sBuffer->GetMmax() &&
        fillPayload["s_buffer_type"] != "stream")
    {
      NS_LOG_FUNCTION(this << "To be sure that we not exceed capacity of S-Buffer!");
      break;
    }

    /*if (amount < sBuffer->GetKeySize())
    {
      NS_LOG_FUNCTION(this << "amount < sBuffer->GetKeySize()"
                           << amount << sBuffer->GetKeySize());
      break;
    }

    const uint32_t qBefore   = qBuffer->GetBitCount();
    const uint32_t qThrBits  = qBuffer->GetMthr();
    const uint32_t qFloorBits =
        (serveReason == QBuffer::ServeReason::RELAY_FEED)
            ? qBuffer->GetRelayFeedFloorBits()
            : qBuffer->GetMthr();

    Ptr<QKDKey> key = qBuffer->GetKey("", true, serveReason);*/


       if (amount < sBuffer->GetKeySize())
    {
      NS_LOG_FUNCTION(this << "amount < sBuffer->GetKeySize()"
                           << amount << sBuffer->GetKeySize());
      break;
    }

    // A18/T1 fix:
    // When LOCAL_FILL runs on a feeder that already has a relay arbitration winner,
    // stop LOCAL_FILL early and preserve one relay-budget worth of slack above qThr.
    if (m_enableRelayAwareFill &&
    m_enableMultiDownstreamSelection &&
    serveReason == QBuffer::ServeReason::LOCAL_FILL &&
    (direction == "enc" || direction == "dec"))
    {
      const uint32_t arbitrationWinnerDst =
          GetRelayArbitrationWinnerForNextHop(dstKmNodeId);

      // Overlay mode:
      // keep LOCAL_FILL fully baseline-like.
      // Do not reserve feeder headroom above threshold.
      if (!m_enablePeriodicRelayWinnerOverlay &&
          !m_enablePeriodicRelayBorrowTicket &&
          arbitrationWinnerDst != 0)
      {
        const uint32_t qLevelBits = qBuffer->GetBitCount();
        const uint32_t qThrBits = qBuffer->GetMthr();
        const uint32_t keySizeBits = qBuffer->GetKeySize();

        uint32_t relayReserveBits =
            GetRelayBorrowBudgetBits(dstKmNodeId, keySizeBits);

        if (relayReserveBits == 0)
        {
          relayReserveBits =
              (m_relayBorrowBatchCapBits > 0)
                  ? m_relayBorrowBatchCapBits
                  : keySizeBits;
        }

        relayReserveBits -= (relayReserveBits % keySizeBits);
        if (relayReserveBits == 0)
        {
          relayReserveBits = keySizeBits;
        }

        const uint32_t minHeadroomBits = qThrBits + relayReserveBits;

        if (qLevelBits <= minHeadroomBits)
        {
          NS_LOG_UNCOND("[A18-LOCAL-FILL-BLOCKED] kms=" << GetNode()->GetId()
                        << " feederNextHop=" << dstKmNodeId
                        << " arbitrationDst=" << arbitrationWinnerDst
                        << " qLevelBits=" << qLevelBits
                        << " qThrBits=" << qThrBits
                        << " relayReserveBits=" << relayReserveBits
                        << " minHeadroomBits=" << minHeadroomBits);
          return result;
        }
      }
    }

    /*const uint32_t qBefore   = qBuffer->GetBitCount();
    const uint32_t qThrBits  = qBuffer->GetMthr();
    const uint32_t qFloorBits =
        (serveReason == QBuffer::ServeReason::RELAY_FEED)
            ? qBuffer->GetRelayFeedFloorBits()
            : qBuffer->GetMthr();

    Ptr<QKDKey> key = qBuffer->GetKey("", true, serveReason);

    if (!key)
    {
      NS_LOG_FUNCTION(this << "QBuffer did not provide key (empty or below threshold). "
                           << "Stopping FILL for dstKmNodeId=" << dstKmNodeId
                           << ", direction=" << direction
                           << ", remaining amount=" << amount);
      break;
    }

    const uint32_t qAfter   = qBuffer->GetBitCount();
    const uint32_t keyBits  = key->GetSizeInBits();*/

    /////
        const uint32_t qBefore   = qBuffer->GetBitCount();
    const uint32_t qThrBits  = qBuffer->GetMthr();
    const uint32_t qKeySizeBits = qBuffer->GetKeySize();

    uint32_t alignedHardFloorBits = m_relayHardFloorBits;
    if (qKeySizeBits > 0 && alignedHardFloorBits % qKeySizeBits != 0)
    {
      alignedHardFloorBits =
          ((alignedHardFloorBits + qKeySizeBits - 1) / qKeySizeBits) * qKeySizeBits;
    }

    const uint32_t relayFeedFloorBits = qBuffer->GetRelayFeedFloorBits();

    const uint32_t qFloorBits =
        (serveReason == QBuffer::ServeReason::RELAY_FEED)
            ? relayFeedFloorBits
            : qBuffer->GetMthr();

    const uint32_t qEffectiveFloorBits =
        std::max(qFloorBits, alignedHardFloorBits);

    const uint32_t projectedAfterOneKey =
        (qKeySizeBits > 0 && qBefore >= qKeySizeBits)
            ? (qBefore - qKeySizeBits)
            : 0u;

    const bool projectedBelowThr =
        (qKeySizeBits > 0) &&
        (qBefore >= qKeySizeBits) &&
        (projectedAfterOneKey < qThrBits);

    const bool projectedBelowFloor =
        (qKeySizeBits > 0) &&
        (qBefore >= qKeySizeBits) &&
        (projectedAfterOneKey < qEffectiveFloorBits);

    uint32_t nearLogCeil = qThrBits;
    if (qKeySizeBits > 0)
    {
      const uint32_t addBits = 3u * qKeySizeBits;
      nearLogCeil =
          (qThrBits > (std::numeric_limits<uint32_t>::max() - addBits))
              ? std::numeric_limits<uint32_t>::max()
              : (qThrBits + addBits);
    }

    const bool nearLogZone = (qBefore <= nearLogCeil);

    if (serveReason == QBuffer::ServeReason::RELAY_FEED ||
        nearLogZone ||
        projectedBelowThr ||
        projectedBelowFloor)
    {
      NS_LOG_UNCOND("[A20-QBUF-SERVE-BEFORE] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " dstKmNodeId=" << dstKmNodeId
                    << " direction=" << direction
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((serveReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " amountRemaining=" << amount
                    << " qBefore=" << qBefore
                    << " qThrBits=" << qThrBits
                    << " relayFeedFloorBits=" << relayFeedFloorBits
                    << " alignedHardFloorBits=" << alignedHardFloorBits
                    << " qEffectiveFloorBits=" << qEffectiveFloorBits
                    << " qKeySizeBits=" << qKeySizeBits
                    << " projectedAfterOneKey=" << projectedAfterOneKey
                    << " projectedBelowThr=" << (projectedBelowThr ? 1 : 0)
                    << " projectedBelowFloor=" << (projectedBelowFloor ? 1 : 0)
                    << " sBufBits=" << sBuffer->GetBitCount()
                    << " sBufReadyBits=" << sBuffer->GetSBitCount());
    }

    Ptr<QKDKey> key = qBuffer->GetKey("", true, serveReason);

    if (!key)
    {
      NS_LOG_UNCOND("[A20-QBUF-SERVE-BLOCK] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " dstKmNodeId=" << dstKmNodeId
                    << " direction=" << direction
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((serveReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " amountRemaining=" << amount
                    << " qBefore=" << qBefore
                    << " qAfterAttempt=" << qBuffer->GetBitCount()
                    << " qThrBits=" << qThrBits
                    << " relayFeedFloorBits=" << relayFeedFloorBits
                    << " alignedHardFloorBits=" << alignedHardFloorBits
                    << " qEffectiveFloorBits=" << qEffectiveFloorBits
                    << " projectedBelowThr=" << (projectedBelowThr ? 1 : 0)
                    << " projectedBelowFloor=" << (projectedBelowFloor ? 1 : 0));

      NS_LOG_FUNCTION(this << "QBuffer did not provide key (empty or below threshold). "
                           << "Stopping FILL for dstKmNodeId=" << dstKmNodeId
                           << ", direction=" << direction
                           << ", remaining amount=" << amount);
      break;
    }

    const uint32_t qAfter   = qBuffer->GetBitCount();
    const uint32_t keyBits  = key->GetSizeInBits();

    const bool belowThrAfter = (qAfter < qThrBits);
    const bool belowFloorAfter = (qAfter < qEffectiveFloorBits);

    const bool crossedThr =
        (qBefore >= qThrBits) &&
        (qAfter < qThrBits);

    const bool crossedFloor =
        (qBefore >= qEffectiveFloorBits) &&
        (qAfter < qEffectiveFloorBits);

    if (serveReason == QBuffer::ServeReason::RELAY_FEED ||
        belowThrAfter ||
        belowFloorAfter ||
        crossedThr ||
        crossedFloor)
    {
      NS_LOG_UNCOND("[A20-QBUF-SERVE-AFTER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " dstKmNodeId=" << dstKmNodeId
                    << " direction=" << direction
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((serveReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " keyId=" << key->GetId()
                    << " keyBits=" << keyBits
                    << " qBefore=" << qBefore
                    << " qAfter=" << qAfter
                    << " qThrBits=" << qThrBits
                    << " relayFeedFloorBits=" << relayFeedFloorBits
                    << " alignedHardFloorBits=" << alignedHardFloorBits
                    << " qEffectiveFloorBits=" << qEffectiveFloorBits
                    << " belowThrAfter=" << (belowThrAfter ? 1 : 0)
                    << " belowFloorAfter=" << (belowFloorAfter ? 1 : 0)
                    << " crossedThr=" << (crossedThr ? 1 : 0)
                    << " crossedFloor=" << (crossedFloor ? 1 : 0)
                    << " sBufBits=" << sBuffer->GetBitCount()
                    << " sBufReadyBits=" << sBuffer->GetSBitCount());
    }

    if (belowFloorAfter)
    {
      NS_LOG_UNCOND("[A20-FLOOR-BREACH] t=" << Simulator::Now().GetSeconds()
                    << " source=Fill"
                    << " kms=" << GetNode()->GetId()
                    << " dstKmNodeId=" << dstKmNodeId
                    << " direction=" << direction
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((serveReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " keyId=" << key->GetId()
                    << " keyBits=" << keyBits
                    << " qBefore=" << qBefore
                    << " qAfter=" << qAfter
                    << " qThrBits=" << qThrBits
                    << " relayFeedFloorBits=" << relayFeedFloorBits
                    << " alignedHardFloorBits=" << alignedHardFloorBits
                    << " qEffectiveFloorBits=" << qEffectiveFloorBits);
    }
    ////

    result.grantedBits += keyBits;

    if (serveReason == QBuffer::ServeReason::RELAY_FEED)
    {
      const uint32_t belowBeforeBits =
          (qBefore < qThrBits) ? (qThrBits - qBefore) : 0u;

      const uint32_t belowAfterBits =
          (qAfter < qThrBits) ? (qThrBits - qAfter) : 0u;

      const uint32_t reserveDeltaBits =
          (belowAfterBits > belowBeforeBits)
              ? (belowAfterBits - belowBeforeBits)
              : 0u;

      result.reserveUsedBelowThrBits += reserveDeltaBits;

      if (qBefore < qThrBits)
      {
        result.servedWhileBelowThrBits += keyBits;
      }

      const uint32_t remainingAboveFloorBits =
          (qAfter > qFloorBits) ? (qAfter - qFloorBits) : 0u;

      result.minRemainingAboveFloorBits =
          std::min(result.minRemainingAboveFloorBits, remainingAboveFloorBits);

      if (remainingAboveFloorBits <= keyBits)
      {
        result.nearFloorEvents += 1;
      }
    }

    fillPayload["keys"].push_back({{"key_ID", key->GetId()}});
    keyIds.push_back(key->GetId());

    sBuffer->StoreKey(key, true);
    sBuffer->MarkKey(key->GetId(), QKDKey::INIT);

    if (keyBits > amount)
    {
      NS_LOG_DEBUG(this << "Trying to FILL beyond buffer capacity! "
                        << keyBits << " / " << sBuffer->GetKeySize());
      break;
    }
    else
    {
      amount -= keyBits;
    }
  }

  if (result.minRemainingAboveFloorBits == std::numeric_limits<uint32_t>::max())
  {
    result.minRemainingAboveFloorBits = 0;
  }

  if (fillPayload["keys"].empty())
  {
    NS_LOG_FUNCTION(this << "fillPayload is EMPTY!");
    return result;
  }

  UpdateLinkState(dstKmNodeId);

  Ipv4Address peerAddress = GetPeerKmAddress(dstKmNodeId);
  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/fill";

  std::string msg = fillPayload.dump();

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", msg);
  std::string hMessage = httpMessage.ToString();

  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = FILL;
  query.peerNodeId = dstKmNodeId;
  query.sBuffer = direction;
  query.keyIds = keyIds;
  
    /*const char* reasonTag =
      (reason == FillReason::RELAY_FEED) ? "relay_feed" : "local_fill";*/
    const char* reasonTag = fillReasonTag.c_str();

  const std::string remoteSBufferType = fillPayload["s_buffer_type"];

  NS_LOG_UNCOND("[A11-FILL-SEND] kms=" << GetNode()->GetId()
                << " dstKmNodeId=" << dstKmNodeId
                << " direction=" << direction
                << " remoteSBufferType=" << remoteSBufferType
                << " reason=" << reasonTag
                << " keyCount=" << keyIds.size()
                << " qBufBitsAfterServe=" << qBuffer->GetBitCount()
                << " sBufBitsAfterInit=" << sBuffer->GetBitCount()
                << " firstKeyId=" << (keyIds.empty() ? std::string("NONE") : keyIds.front())
                << " lastKeyId=" << (keyIds.empty() ? std::string("NONE") : keyIds.back()));

    /*if ((reason == FillReason::LOCAL_FILL) &&
      (direction == "enc" || direction == "dec") &&
      result.grantedBits > 0)
    {
      auto creditIt = m_relayEmergencyCreditBitsByNextHop.find(dstKmNodeId);
      if (creditIt != m_relayEmergencyCreditBitsByNextHop.end() &&
          creditIt->second > 0)
      {
        const uint32_t consumedCreditBits =
            std::min(creditIt->second, result.grantedBits);

        creditIt->second -= consumedCreditBits;

        NS_LOG_UNCOND("[A16-CREDIT-CONSUME] kms=" << GetNode()->GetId()
                      << " nextHop=" << dstKmNodeId
                      << " direction=" << direction
                      << " localFillGrantedBits=" << result.grantedBits
                      << " consumedCreditBits=" << consumedCreditBits
                      << " creditRemainingBits=" << creditIt->second);

        if (creditIt->second == 0)
        {
          m_relayEmergencyCreditBitsByNextHop.erase(creditIt);
        }
      }
    }*/


  // A11 pending guard:
  // mark LOCAL feeder fill as in-flight only when we are really sending a LOCAL_FILL request
/*if (direction == "enc" || direction == "dec")
{
    const bool isFeederFill =
    (reason == FillReason::LOCAL_FILL) ||
    (reason == FillReason::RELAY_FEED) ||
    (reason == FillReason::PREPOSITION_FEED);

    if (isFeederFill)
    {
        m_relayLocalFillPendingByNextHop[dstKmNodeId] = true;

        const char* pendingReasonTag = fillReasonTag.c_str();

        NS_LOG_UNCOND("[A11-LOCAL-FILL-PENDING-SET] kms=" << GetNode()->GetId()
                      << " nextHop=" << dstKmNodeId
                      << " direction=" << directionx
                      << " reason=" << pendingReasonTag
                      << " grantedBits=" << result.grantedBits);
    }
  }*/

  if (direction == "enc" || direction == "dec")
  {
      const bool isFeederFill =
      (reason == FillReason::LOCAL_FILL) ||
      (reason == FillReason::RELAY_FEED) ||
      (reason == FillReason::PREPOSITION_FEED);

      if (isFeederFill && result.grantedBits > 0)
      {
          m_relayLocalFillPendingByNextHop[dstKmNodeId] = true;

          const char* pendingReasonTag = fillReasonTag.c_str();

          NS_LOG_UNCOND("[A11-LOCAL-FILL-PENDING-SET] kms=" << GetNode()->GetId()
                        << " nextHop=" << dstKmNodeId
                        << " direction=" << direction
                        << " reason=" << pendingReasonTag
                        << " grantedBits=" << result.grantedBits);
      }
  }

  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);
  NS_LOG_FUNCTION(this << "Packet sent" << dstKmNodeId
                       << packet->GetUid() << packet->GetSize());

  return result;
}

Ptr<SBuffer>
QKDKeyManagerSystemApplication::GetSBuffer(uint32_t dstKmNodeId, std::string type)
{
  NS_LOG_FUNCTION(this << dstKmNodeId << type);
  if(type == "enc"){
    auto it = m_keys_enc.find(dstKmNodeId);
    if(it != m_keys_enc.end())
      return it->second;
  }else if(type == "dec"){
    auto it = m_keys_dec.find(dstKmNodeId);
    if(it != m_keys_dec.end())
      return it->second;
  }else
    NS_LOG_FUNCTION(this << "unknown type" << type);

  return NULL;
}

uint32_t
QKDKeyManagerSystemApplication::GetRelayDeficitBits(uint32_t relayDstKmNodeId) const
{
  auto it = m_keys_enc.find(relayDstKmNodeId);
  if (it == m_keys_enc.end() || !it->second)
  {
    return 0;
  }

  Ptr<SBuffer> sb = it->second;
  if (sb->GetType() != SBuffer::Type::RELAY_SBUFFER)
  {
    return 0;
  }

  const uint32_t level = sb->GetBitCount();
  const uint32_t cap   = sb->GetMmax();

  return (cap > level) ? (cap - level) : 0u;
}

bool
QKDKeyManagerSystemApplication::SharesFeederWithFixedWinner(uint32_t relayDstKmNodeId,
                                                            uint32_t nextHop) const
{
  if (!m_enableRelayFixedWinnerDebug || m_relayFixedWinnerDst == 0)
  {
    return false;
  }

  if (relayDstKmNodeId == m_relayFixedWinnerDst)
  {
    return false;
  }

  // A16 path-wise fixed winner:
  // sharing is decided by route overlap on the current feeder nextHop,
  // not by existence/type of local RELAY_SBUFFER(finalDst).
  QKDLocationRegisterEntry winnerConn =
      GetController()->GetRoute(m_relayFixedWinnerDst);

  return (winnerConn.GetNextHop() == nextHop);
}


/*uint32_t
QKDKeyManagerSystemApplication::GetRelayActiveThresholdBits(uint32_t nextHop) const
{
  Ptr<QBuffer> qBuffer =
      const_cast<QKDKeyManagerSystemApplication*>(this)->GetQBuffer(nextHop);
  NS_ASSERT(qBuffer);

  const uint32_t qThrBits   = qBuffer->GetMthr();
  const uint32_t qFloorBits = qBuffer->GetRelayFeedFloorBits();

  uint32_t creditBits = 0;
  auto it = m_relayEmergencyCreditBitsByNextHop.find(nextHop);
  if (it != m_relayEmergencyCreditBitsByNextHop.end())
  {
    const uint32_t maxShiftBits =
        (qThrBits > qFloorBits) ? (qThrBits - qFloorBits) : 0u;

    creditBits = std::min(it->second, maxShiftBits);
  }

  if (qThrBits > creditBits)
  {
    return std::max(qThrBits - creditBits, qFloorBits);
  }

  return qFloorBits;
}*/

/*uint32_t
QKDKeyManagerSystemApplication::GetRelayActiveThresholdBits(uint32_t nextHop) const
{
  Ptr<QBuffer> qBuffer =
      const_cast<QKDKeyManagerSystemApplication*>(this)->GetQBuffer(nextHop);
  NS_ASSERT(qBuffer);

  return qBuffer->GetMthr();
}*/


uint32_t
QKDKeyManagerSystemApplication::GetRelayActiveThresholdBits(uint32_t nextHop) const
{
  Ptr<QBuffer> qBuffer =
      const_cast<QKDKeyManagerSystemApplication*>(this)->GetQBuffer(nextHop);
  NS_ASSERT(qBuffer);

  const uint32_t qThrBits   = qBuffer->GetMthr();
  const uint32_t qFloorBits = qBuffer->GetRelayFeedFloorBits();

  uint32_t creditBits = 0;
  auto it = m_relayEmergencyCreditBitsByNextHop.find(nextHop);
  if (it != m_relayEmergencyCreditBitsByNextHop.end())
  {
    const uint32_t maxShiftBits =
        (qThrBits > qFloorBits) ? (qThrBits - qFloorBits) : 0u;

    creditBits = std::min(it->second, maxShiftBits);
  }

  if (qThrBits > creditBits)
  {
    return std::max(qThrBits - creditBits, qFloorBits);
  }

  return qFloorBits;
}

uint32_t
QKDKeyManagerSystemApplication::GetFixedWinnerFeederReserveBits(uint32_t keySizeBits) const
{
  /*uint32_t reserveBits =
      (m_relayBorrowBatchCapBits > 0)
          ? m_relayBorrowBatchCapBits
          : (8u * keySizeBits);

  reserveBits -= (reserveBits % keySizeBits);

  if (reserveBits == 0)
  {
    reserveBits = keySizeBits;
  }*/

  uint32_t reserveBits =
    (m_relayBorrowBatchCapBits > 0)
        ? m_relayBorrowBatchCapBits
        : (8u * keySizeBits);

  reserveBits -= (reserveBits % keySizeBits);

  if (reserveBits == 0)
  {
    reserveBits = keySizeBits;
  }

  return reserveBits;
}

bool
QKDKeyManagerSystemApplication::IsFixedWinnerFeeder(uint32_t localDstKmNodeId) const
{
  if (!m_enableRelayFixedWinnerDebug || m_relayFixedWinnerDst == 0)
  {
    return false;
  }

  // A16 path-wise fixed winner:
  // this feeder is protected if the fixed far flow uses it on the current node.
  QKDLocationRegisterEntry winnerConn =
      GetController()->GetRoute(m_relayFixedWinnerDst);

  return (winnerConn.GetNextHop() == localDstKmNodeId);
}



/*
uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  const uint32_t nextHop =
      GetController()->GetRoute(relayDstKmNodeId).GetNextHop();

  const double weight =
      GetRelayPolicyWeight(relayDstKmNodeId, nextHop);

  uint64_t score =
      static_cast<uint64_t>(std::llround(double(deficit) * weight));

  if (m_enableRelayFairness)
  {
    const double nowSec = Simulator::Now().GetSeconds();

    double ageSec = nowSec;
    auto it = m_lastRelayAssistSec.find(relayDstKmNodeId);
    if (it != m_lastRelayAssistSec.end())
    {
      ageSec = nowSec - it->second;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    uint64_t starvationBonus =
        static_cast<uint64_t>(ageSec * double(m_relayStarvationBonusBitsPerSec));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  // dominant guard necháme působit jen na lokální base-score,
  // ne na novou starvation korekci
  if (m_enableDominantFlowGuard)
  {
    const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
    const double recentShare   = GetRecentBorrowShare(relayDstKmNodeId, nextHop);

    if (dominantDst != 0 &&
        relayDstKmNodeId == dominantDst &&
        recentShare >= m_relayRecentBorrowShareCap)
    {
      score = static_cast<uint64_t>(
          std::llround(double(score) * m_relayDominantPenaltyFrac));
    }
  }

  if (m_enableRelayFlowDebt)
  {
    const uint64_t debtBits = GetRelayFlowDebtBitsForDst(relayDstKmNodeId);
    const uint64_t debtBonus =
        static_cast<uint64_t>(std::llround(
            m_relayFlowDebtWeightFrac * static_cast<double>(debtBits)));
    score += debtBonus;
  }

  if (m_enableRelayUrgencyExchange)
  {
    const uint64_t remoteUrgencyBits =
        PeekRemoteRelayUrgencyBits(relayDstKmNodeId);

    const uint64_t remoteBonus =
        static_cast<uint64_t>(std::llround(
            m_remoteRelayUrgencyWeightFrac *
            static_cast<double>(remoteUrgencyBits)));

    score += remoteBonus;
  }

  return static_cast<uint32_t>(score);
}*/


/*uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  // Simplified hybrid:
  // Above threshold we want behaviour close to A0.
  // Therefore the winner selection should be driven mainly by actual relay deficit,
  // with at most a simple starvation bonus.
  uint64_t score = deficit;

  if (m_enableRelayFairness)
  {
    const double nowSec = Simulator::Now().GetSeconds();

    double ageSec = nowSec;
    auto it = m_lastRelayAssistSec.find(relayDstKmNodeId);
    if (it != m_lastRelayAssistSec.end())
    {
      ageSec = nowSec - it->second;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    uint64_t starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  return static_cast<uint32_t>(score);
}*/


/*uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  // Use relay priority as a simple proxy for path length / service importance.
  // We do NOT want pure distance-only selection.
  // Deficit stays primary, distance only biases the decision mildly.
  uint32_t prio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    prio = std::max<uint32_t>(1u, pIt->second);
  }


  // Softer distance/priority bonus for production A11:
  // prio=1 -> 1.00x
  // prio=2 -> 1.15x
  // prio=3 -> 1.30x
  const uint64_t distanceBiasPct = 100u + 15u * uint64_t(prio - 1u);

  uint64_t score =
      (uint64_t(deficit) * distanceBiasPct) / 100u;

  if (m_enableRelayFairness)
  {
    const double nowSec = Simulator::Now().GetSeconds();

    double ageSec = nowSec;
    auto it = m_lastRelayAssistSec.find(relayDstKmNodeId);
    if (it != m_lastRelayAssistSec.end())
    {
      ageSec = nowSec - it->second;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    uint64_t starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  return static_cast<uint32_t>(score);
}*/


/*
uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  // 1) Base score = deficit + mild priority bias
  uint32_t prio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    prio = std::max<uint32_t>(1u, pIt->second);
  }

  // prio=1 -> 1.00x
  // prio=2 -> 1.15x
  // prio=3 -> 1.30x
  const uint64_t distanceBiasPct = 100u + 15u * uint64_t(prio - 1u);

  uint64_t score =
      (uint64_t(deficit) * distanceBiasPct) / 100u;

  const double nowSec = Simulator::Now().GetSeconds();

  // Find the most recent "help" timestamp for this relay flow
  double lastHelpSec = -1.0;

  auto itAssist = m_lastRelayAssistSec.find(relayDstKmNodeId);
  if (itAssist != m_lastRelayAssistSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itAssist->second);
  }

  auto itBorrow = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (itBorrow != m_lastRelayBorrowSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itBorrow->second);
  }

  // 2) Starvation-age bonus
  if (m_enableRelayFairness)
  {
    double ageSec = nowSec;
    if (lastHelpSec >= 0.0)
    {
      ageSec = nowSec - lastHelpSec;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    uint64_t starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  // 3) Cooldown-aware compensation:
  // recently helped branch gets a temporary penalty,
  // so one winner does not get selected again and again.
  if (m_relayRecentHelpPenaltyFrac > 0.0 &&
      m_relayBorrowCooldownSec > 0.0 &&
      lastHelpSec >= 0.0)
  {
    double recentAgeSec = nowSec - lastHelpSec;
    if (recentAgeSec < 0.0)
    {
      recentAgeSec = 0.0;
    }

    if (recentAgeSec < m_relayBorrowCooldownSec)
    {
      const double freshness =
          1.0 - (recentAgeSec / m_relayBorrowCooldownSec);

      const uint64_t recentPenalty =
          static_cast<uint64_t>(std::llround(
              freshness *
              m_relayRecentHelpPenaltyFrac *
              static_cast<double>(score)));

      if (recentPenalty >= score)
      {
        score = 0ull;
      }
      else
      {
        score -= recentPenalty;
      }
    }
  }

  // 4) Keep optional debt / remote urgency extensions unchanged
  if (m_enableRelayFlowDebt)
  {
    const uint64_t debtBits = GetRelayFlowDebtBitsForDst(relayDstKmNodeId);
    const uint64_t debtBonus =
        static_cast<uint64_t>(std::llround(
            m_relayFlowDebtWeightFrac * static_cast<double>(debtBits)));
    score += debtBonus;
  }

  if (m_enableRelayUrgencyExchange)
  {
    const uint64_t remoteUrgencyBits =
        PeekRemoteRelayUrgencyBits(relayDstKmNodeId);

    const uint64_t remoteBonus =
        static_cast<uint64_t>(std::llround(
            m_remoteRelayUrgencyWeightFrac *
            static_cast<double>(remoteUrgencyBits)));

    score += remoteBonus;
  }

  return static_cast<uint32_t>(score);
}*/

/*
uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  const uint32_t nextHop =
      GetController()->GetRoute(relayDstKmNodeId).GetNextHop();

  // ------------------------------------------------------------
  // 1) Base deficit term
  // ------------------------------------------------------------
  uint64_t score = deficit;
  const uint64_t baseDeficitScore = deficit;

  // ------------------------------------------------------------
  // 2) Distance-aware bonus (novelty term)
  //    relayPriority is used as distance / service proxy.
  //    Farther / more important relay branches get stronger bonus.
  // ------------------------------------------------------------
  uint32_t myPrio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    myPrio = std::max<uint32_t>(1u, pIt->second);
  }

  double maxPrio = 1.0;
  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    auto candPrioIt = m_relayPriority.find(candDst);
    if (candPrioIt != m_relayPriority.end())
    {
      maxPrio = std::max(maxPrio,
                         double(std::max<uint32_t>(1u, candPrioIt->second)));
    }
  }

  const double prioNorm = double(myPrio) / std::max(1.0, maxPrio);

  uint64_t distanceBonus = 0ull;
  if (m_enableRelayDistanceBias)
  {
    distanceBonus = static_cast<uint64_t>(std::llround(
        m_relayDistanceBiasFrac *
        prioNorm *
        static_cast<double>(deficit)));

    if (distanceBonus > m_relayDistanceBonusCapBits)
    {
      distanceBonus = m_relayDistanceBonusCapBits;
    }

    score += distanceBonus;
  }

  // ------------------------------------------------------------
  // 3) Starvation-age bonus
  // ------------------------------------------------------------
  const double nowSec = Simulator::Now().GetSeconds();
  double lastHelpSec = -1.0;

  auto itAssist = m_lastRelayAssistSec.find(relayDstKmNodeId);
  if (itAssist != m_lastRelayAssistSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itAssist->second);
  }

  auto itBorrow = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (itBorrow != m_lastRelayBorrowSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itBorrow->second);
  }

  uint64_t starvationBonus = 0ull;
  if (m_enableRelayFairness)
  {
    double ageSec = nowSec;
    if (lastHelpSec >= 0.0)
    {
      ageSec = nowSec - lastHelpSec;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  // ------------------------------------------------------------
  // 4) Optional local starvation debt
  // ------------------------------------------------------------
  uint64_t debtBonus = 0ull;
  if (m_enableRelayFlowDebt)
  {
    const uint64_t debtBits = GetRelayFlowDebtBitsForDst(relayDstKmNodeId);
    debtBonus =
        static_cast<uint64_t>(std::llround(
            m_relayFlowDebtWeightFrac * static_cast<double>(debtBits)));
    score += debtBonus;
  }

  // ------------------------------------------------------------
  // 5) Optional downstream urgency
  // ------------------------------------------------------------
  uint64_t remoteBonus = 0ull;
  if (m_enableRelayUrgencyExchange)
  {
    const uint64_t remoteUrgencyBits =
        PeekRemoteRelayUrgencyBits(relayDstKmNodeId);

    remoteBonus =
        static_cast<uint64_t>(std::llround(
            m_remoteRelayUrgencyWeightFrac *
            static_cast<double>(remoteUrgencyBits)));

    score += remoteBonus;
  }

  // ------------------------------------------------------------
  // 6) Cooldown-aware recent-help penalty
  // ------------------------------------------------------------
  uint64_t recentPenalty = 0ull;
  if (m_relayRecentHelpPenaltyFrac > 0.0 &&
      m_relayBorrowCooldownSec > 0.0 &&
      lastHelpSec >= 0.0)
  {
    double recentAgeSec = nowSec - lastHelpSec;
    if (recentAgeSec < 0.0)
    {
      recentAgeSec = 0.0;
    }

    if (recentAgeSec < m_relayBorrowCooldownSec)
    {
      const double freshness =
          1.0 - (recentAgeSec / m_relayBorrowCooldownSec);

      recentPenalty =
          static_cast<uint64_t>(std::llround(
              freshness *
              m_relayRecentHelpPenaltyFrac *
              static_cast<double>(score)));

      if (recentPenalty >= score)
      {
        score = 0ull;
      }
      else
      {
        score -= recentPenalty;
      }
    }
  }

  // ------------------------------------------------------------
  // 7) Penalize already dominant branch, not non-dominant branches
  // ------------------------------------------------------------
  uint64_t dominantPenalty = 0ull;
  if (m_enableDominantFlowGuard)
  {
    const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
    const double recentShare   = GetRecentBorrowShare(relayDstKmNodeId, nextHop);

    if (dominantDst != 0 &&
        relayDstKmNodeId == dominantDst &&
        recentShare >= m_relayRecentBorrowShareCap)
    {
      const uint64_t penalizedScore =
          static_cast<uint64_t>(std::llround(
              double(score) * m_relayDominantPenaltyFrac));

      if (penalizedScore <= score)
      {
        dominantPenalty = score - penalizedScore;
        score = penalizedScore;
      }
    }
  }

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-SCORE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " deficit=" << deficit
                  << " base=" << baseDeficitScore
                  << " prio=" << myPrio
                  << " prioNorm=" << prioNorm
                  << " distanceBonus=" << distanceBonus
                  << " starvationBonus=" << starvationBonus
                  << " debtBonus=" << debtBonus
                  << " remoteBonus=" << remoteBonus
                  << " recentPenalty=" << recentPenalty
                  << " dominantPenalty=" << dominantPenalty
                  << " finalScore=" << score);
  }

  return static_cast<uint32_t>(score);
}*/

/*
uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  const uint32_t nextHop =
      GetController()->GetRoute(relayDstKmNodeId).GetNextHop();

  // ------------------------------------------------------------
  // 1) Base deficit term
  // ------------------------------------------------------------
  uint64_t score = deficit;
  const uint64_t baseDeficitScore = deficit;

  // ------------------------------------------------------------
  // 2) Distance-aware bonus
  // ------------------------------------------------------------
  uint32_t myPrio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    myPrio = std::max<uint32_t>(1u, pIt->second);
  }

  double maxPrio = 1.0;
  uint32_t farthestDst = relayDstKmNodeId;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    auto candPrioIt = m_relayPriority.find(candDst);
    const uint32_t candPrio =
        (candPrioIt != m_relayPriority.end())
            ? std::max<uint32_t>(1u, candPrioIt->second)
            : 1u;

    if (double(candPrio) > maxPrio)
    {
      maxPrio = double(candPrio);
      farthestDst = candDst;
    }
  }

  const double prioNorm = double(myPrio) / std::max(1.0, maxPrio);

  uint64_t distanceBonus = 0ull;
  if (m_enableRelayDistanceBias)
  {
    distanceBonus = static_cast<uint64_t>(std::llround(
        m_relayDistanceBiasFrac *
        prioNorm *
        static_cast<double>(deficit)));

    if (distanceBonus > m_relayDistanceBonusCapBits)
    {
      distanceBonus = m_relayDistanceBonusCapBits;
    }

    score += distanceBonus;
  }

  // ------------------------------------------------------------
  // 2b) Farthest-rank bonus
  // Give a small but explicit extra push to the farthest contender
  // on the same feeder. This is the "protect the most vulnerable
  // downstream branch" term.
  // ------------------------------------------------------------
  uint64_t farthestRankBonus = 0ull;
  if (m_enableRelayDistanceBias && relayDstKmNodeId == farthestDst)
  {
    farthestRankBonus = static_cast<uint64_t>(std::llround(
        0.20 * static_cast<double>(deficit)));

    if (farthestRankBonus > 16384ull)
    {
      farthestRankBonus = 16384ull;
    }

    score += farthestRankBonus;
  }

  // ------------------------------------------------------------
  // 3) Starvation-age bonus
  // ------------------------------------------------------------
  const double nowSec = Simulator::Now().GetSeconds();
  double lastHelpSec = -1.0;

  auto itAssist = m_lastRelayAssistSec.find(relayDstKmNodeId);
  if (itAssist != m_lastRelayAssistSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itAssist->second);
  }

  auto itBorrow = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (itBorrow != m_lastRelayBorrowSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itBorrow->second);
  }

  uint64_t starvationBonus = 0ull;
  if (m_enableRelayFairness)
  {
    double ageSec = nowSec;
    if (lastHelpSec >= 0.0)
    {
      ageSec = nowSec - lastHelpSec;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  // ------------------------------------------------------------
  // 3b) Least-served / under-served bonus
  // If a branch borrowed little or nothing in the recent window,
  // it gets extra score. This directly targets the "protect the
  // weakest flow without killing others" objective.
  // ------------------------------------------------------------
  uint64_t underServedBonus = 0ull;
  {
    const double recentShare = GetRecentBorrowShare(relayDstKmNodeId, nextHop);

    double shareNorm = 0.0;
    if (m_relayRecentBorrowShareCap > 0.0)
    {
      shareNorm = recentShare / m_relayRecentBorrowShareCap;
    }

    if (shareNorm < 0.0)
    {
      shareNorm = 0.0;
    }
    if (shareNorm > 1.0)
    {
      shareNorm = 1.0;
    }

    const double underServedFrac = 1.0 - shareNorm;

    underServedBonus = static_cast<uint64_t>(std::llround(
        0.30 * underServedFrac * static_cast<double>(deficit)));

    if (underServedBonus > 24576ull)
    {
      underServedBonus = 24576ull;
    }

    score += underServedBonus;
  }

  // ------------------------------------------------------------
  // 4) Optional local starvation debt
  // ------------------------------------------------------------
  uint64_t debtBonus = 0ull;
  if (m_enableRelayFlowDebt)
  {
    const uint64_t debtBits = GetRelayFlowDebtBitsForDst(relayDstKmNodeId);
    debtBonus =
        static_cast<uint64_t>(std::llround(
            m_relayFlowDebtWeightFrac * static_cast<double>(debtBits)));
    score += debtBonus;
  }

  // ------------------------------------------------------------
  // 5) Optional downstream urgency
  // ------------------------------------------------------------
  uint64_t remoteBonus = 0ull;
  if (m_enableRelayUrgencyExchange)
  {
    const uint64_t remoteUrgencyBits =
        PeekRemoteRelayUrgencyBits(relayDstKmNodeId);

    remoteBonus =
        static_cast<uint64_t>(std::llround(
            m_remoteRelayUrgencyWeightFrac *
            static_cast<double>(remoteUrgencyBits)));

    score += remoteBonus;
  }

  // ------------------------------------------------------------
  // 6) Cooldown-aware recent-help penalty
  // ------------------------------------------------------------
  uint64_t recentPenalty = 0ull;
  if (m_relayRecentHelpPenaltyFrac > 0.0 &&
      m_relayBorrowCooldownSec > 0.0 &&
      lastHelpSec >= 0.0)
  {
    double recentAgeSec = nowSec - lastHelpSec;
    if (recentAgeSec < 0.0)
    {
      recentAgeSec = 0.0;
    }

    if (recentAgeSec < m_relayBorrowCooldownSec)
    {
      const double freshness =
          1.0 - (recentAgeSec / m_relayBorrowCooldownSec);

      recentPenalty =
          static_cast<uint64_t>(std::llround(
              freshness *
              m_relayRecentHelpPenaltyFrac *
              static_cast<double>(score)));

      if (recentPenalty >= score)
      {
        score = 0ull;
      }
      else
      {
        score -= recentPenalty;
      }
    }
  }

  // ------------------------------------------------------------
  // 7) Penalize already dominant branch itself
  // ------------------------------------------------------------
  uint64_t dominantPenalty = 0ull;
  if (m_enableDominantFlowGuard)
  {
    const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
    const double recentShare   = GetRecentBorrowShare(relayDstKmNodeId, nextHop);

    if (dominantDst != 0 &&
        relayDstKmNodeId == dominantDst &&
        recentShare >= m_relayRecentBorrowShareCap)
    {
      const uint64_t penalizedScore =
          static_cast<uint64_t>(std::llround(
              double(score) * m_relayDominantPenaltyFrac));

      if (penalizedScore <= score)
      {
        dominantPenalty = score - penalizedScore;
        score = penalizedScore;
      }
    }
  }

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-SCORE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " deficit=" << deficit
                  << " base=" << baseDeficitScore
                  << " prio=" << myPrio
                  << " prioNorm=" << prioNorm
                  << " distanceBonus=" << distanceBonus
                  << " farthestRankBonus=" << farthestRankBonus
                  << " starvationBonus=" << starvationBonus
                  << " underServedBonus=" << underServedBonus
                  << " debtBonus=" << debtBonus
                  << " remoteBonus=" << remoteBonus
                  << " recentPenalty=" << recentPenalty
                  << " dominantPenalty=" << dominantPenalty
                  << " finalScore=" << score);
  }

  return static_cast<uint32_t>(score);
}*/

/*
uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  const uint32_t nextHop =
      GetController()->GetRoute(relayDstKmNodeId).GetNextHop();

  // ------------------------------------------------------------
  // 1) Base deficit term
  // ------------------------------------------------------------
  uint64_t score = deficit;
  const uint64_t baseDeficitScore = deficit;

    // ------------------------------------------------------------
  // 2) Explicit admin priority bonus + explicit path-length bonus
  // ------------------------------------------------------------
  uint32_t myPrio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    myPrio = std::max<uint32_t>(1u, pIt->second);
  }

  const uint32_t myHop =
      std::max<uint32_t>(1u, GetController()->GetRoute(relayDstKmNodeId).GetHop());

  double maxPrio = double(myPrio);
  double maxHop  = double(myHop);

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    auto candPrioIt = m_relayPriority.find(candDst);
    if (candPrioIt != m_relayPriority.end())
    {
      maxPrio = std::max(maxPrio,
                         double(std::max<uint32_t>(1u, candPrioIt->second)));
    }

    maxHop = std::max(maxHop,
                      double(std::max<uint32_t>(1u, candConn.GetHop())));
  }

  const double prioNorm = double(myPrio) / std::max(1.0, maxPrio);
  const double hopNorm  = double(myHop)  / std::max(1.0, maxHop);

  uint64_t priorityBonus = 0ull;
  if (m_enableRelayPriorityBias)
  {
    priorityBonus = static_cast<uint64_t>(std::llround(
        m_relayPriorityBiasFrac *
        prioNorm *
        static_cast<double>(deficit)));

    if (priorityBonus > m_relayPriorityBonusCapBits)
    {
      priorityBonus = m_relayPriorityBonusCapBits;
    }

    score += priorityBonus;
  }

  uint64_t distanceBonus = 0ull;
  if (m_enableRelayDistanceBias)
  {
    distanceBonus = static_cast<uint64_t>(std::llround(
        m_relayDistanceBiasFrac *
        hopNorm *
        static_cast<double>(deficit)));

    if (distanceBonus > m_relayDistanceBonusCapBits)
    {
      distanceBonus = m_relayDistanceBonusCapBits;
    }

    score += distanceBonus;
  }

  // ------------------------------------------------------------
  // 3) Starvation-age bonus
  // ------------------------------------------------------------
  const double nowSec = Simulator::Now().GetSeconds();
  double lastHelpSec = -1.0;

  auto itAssist = m_lastRelayAssistSec.find(relayDstKmNodeId);
  if (itAssist != m_lastRelayAssistSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itAssist->second);
  }

  auto itBorrow = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (itBorrow != m_lastRelayBorrowSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itBorrow->second);
  }

  uint64_t starvationBonus = 0ull;
  if (m_enableRelayFairness)
  {
    double ageSec = nowSec;
    if (lastHelpSec >= 0.0)
    {
      ageSec = nowSec - lastHelpSec;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  // ------------------------------------------------------------
  // 4) Optional local starvation debt
  // ------------------------------------------------------------
  uint64_t debtBonus = 0ull;
  if (m_enableRelayFlowDebt)
  {
    const uint64_t debtBits = GetRelayFlowDebtBitsForDst(relayDstKmNodeId);
    debtBonus =
        static_cast<uint64_t>(std::llround(
            m_relayFlowDebtWeightFrac * static_cast<double>(debtBits)));
    score += debtBonus;
  }

  // ------------------------------------------------------------
  // 5) Optional downstream urgency
  // ------------------------------------------------------------
  uint64_t remoteBonus = 0ull;
  if (m_enableRelayUrgencyExchange)
  {
    const uint64_t remoteUrgencyBits =
        PeekRemoteRelayUrgencyBits(relayDstKmNodeId);

    remoteBonus =
        static_cast<uint64_t>(std::llround(
            m_remoteRelayUrgencyWeightFrac *
            static_cast<double>(remoteUrgencyBits)));

    score += remoteBonus;
  }

  // ------------------------------------------------------------
  // 6) Cooldown-aware recent-help penalty
  // ------------------------------------------------------------
  uint64_t recentPenalty = 0ull;
  if (m_relayRecentHelpPenaltyFrac > 0.0 &&
      m_relayBorrowCooldownSec > 0.0 &&
      lastHelpSec >= 0.0)
  {
    double recentAgeSec = nowSec - lastHelpSec;
    if (recentAgeSec < 0.0)
    {
      recentAgeSec = 0.0;
    }

    if (recentAgeSec < m_relayBorrowCooldownSec)
    {
      const double freshness =
          1.0 - (recentAgeSec / m_relayBorrowCooldownSec);

      recentPenalty =
          static_cast<uint64_t>(std::llround(
              freshness *
              m_relayRecentHelpPenaltyFrac *
              static_cast<double>(score)));

      if (recentPenalty >= score)
      {
        score = 0ull;
      }
      else
      {
        score -= recentPenalty;
      }
    }
  }

  // ------------------------------------------------------------
  // 7) Penalize already dominant branch itself
  // ------------------------------------------------------------
  uint64_t dominantPenalty = 0ull;
  if (m_enableDominantFlowGuard)
  {
    const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
    const double recentShare   = GetRecentBorrowShare(relayDstKmNodeId, nextHop);

    if (dominantDst != 0 &&
        relayDstKmNodeId == dominantDst &&
        recentShare >= m_relayRecentBorrowShareCap)
    {
      const uint64_t penalizedScore =
          static_cast<uint64_t>(std::llround(
              double(score) * m_relayDominantPenaltyFrac));

      if (penalizedScore <= score)
      {
        dominantPenalty = score - penalizedScore;
        score = penalizedScore;
      }
    }
  }

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-SCORE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " deficit=" << deficit
                  << " base=" << baseDeficitScore
                  << " prio=" << myPrio
                  << " prioNorm=" << prioNorm
                  << " distanceBonus=" << distanceBonus
                  << " starvationBonus=" << starvationBonus
                  << " debtBonus=" << debtBonus
                  << " remoteBonus=" << remoteBonus
                  << " recentPenalty=" << recentPenalty
                  << " dominantPenalty=" << dominantPenalty
                  << " finalScore=" << score);
  }

  return static_cast<uint32_t>(score);
}*/


uint32_t
QKDKeyManagerSystemApplication::GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId)
{
  const uint32_t deficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (deficit == 0)
  {
    return 0;
  }

  const uint32_t nextHop =
      GetController()->GetRoute(relayDstKmNodeId).GetNextHop();

  auto sbIt = m_keys_enc.find(relayDstKmNodeId);
  Ptr<SBuffer> mySb =
      (sbIt != m_keys_enc.end()) ? sbIt->second : nullptr;

  const uint32_t relayCapBits =
      (mySb && mySb->GetMmax() > 0)
          ? mySb->GetMmax()
          : std::max<uint32_t>(1u, deficit);

  // ------------------------------------------------------------
  // 1) Hybrid base term:
  //    normalized relay deficit + normalized offered-rate pressure
  // ------------------------------------------------------------
  uint32_t myPrio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    myPrio = std::max<uint32_t>(1u, pIt->second);
  }

  uint32_t myRate = 1u;
  auto rItSelf = m_relayOfferedRateBps.find(relayDstKmNodeId);
  if (rItSelf != m_relayOfferedRateBps.end())
  {
    myRate = std::max<uint32_t>(1u, rItSelf->second);
  }

  const uint32_t myHop =
      std::max<uint32_t>(1u, GetController()->GetRoute(relayDstKmNodeId).GetHop());

  double maxPrio = double(myPrio);
  double maxHop  = double(myHop);
  double maxRate = double(myRate);

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    auto candPrioIt = m_relayPriority.find(candDst);
    if (candPrioIt != m_relayPriority.end())
    {
      maxPrio = std::max(maxPrio,
                         double(std::max<uint32_t>(1u, candPrioIt->second)));
    }

    auto candRateIt = m_relayOfferedRateBps.find(candDst);
    if (candRateIt != m_relayOfferedRateBps.end())
    {
      maxRate = std::max(maxRate,
                         double(std::max<uint32_t>(1u, candRateIt->second)));
    }

    maxHop = std::max(maxHop,
                      double(std::max<uint32_t>(1u, candConn.GetHop())));
  }

  const double prioNorm    = double(myPrio) / std::max(1.0, maxPrio);
  const double hopNorm     = double(myHop)  / std::max(1.0, maxHop);
  const double rateNorm    = double(myRate) / std::max(1.0, maxRate);
  const double deficitNorm = double(deficit) / double(std::max<uint32_t>(1u, relayCapBits));

  double wDef = std::max(0.0, m_relayBaseDeficitWeightFrac);
  double wRate = std::max(0.0, m_relayBaseRateWeightFrac);
  const double wSum = wDef + wRate;

  if (wSum <= 0.0)
  {
    wDef = 1.0;
    wRate = 0.0;
  }
  else
  {
    wDef /= wSum;
    wRate /= wSum;
  }

  uint64_t baseScore = deficit;
  if (m_enableRelayRateAwareBaseScore)
  {
    const double baseNeedNorm =
        (wDef  * deficitNorm) +
        (wRate * rateNorm);

    baseScore = static_cast<uint64_t>(std::llround(
        baseNeedNorm * static_cast<double>(relayCapBits)));

    if (baseScore == 0ull)
    {
      baseScore = 1ull;
    }
  }

  uint64_t score = baseScore;
  const uint64_t baseDeficitScore = deficit;
  const uint64_t baseHybridScore  = baseScore;

  // ------------------------------------------------------------
  // 2) Explicit admin priority bonus + explicit path-length bonus
  //    IMPORTANT: bonuses are now scaled by hybrid base score,
  //    not by raw deficit only.
  // ------------------------------------------------------------
  uint64_t priorityBonus = 0ull;
  if (m_enableRelayPriorityBias)
  {
    priorityBonus = static_cast<uint64_t>(std::llround(
        m_relayPriorityBiasFrac *
        prioNorm *
        static_cast<double>(baseScore)));

    if (priorityBonus > m_relayPriorityBonusCapBits)
    {
      priorityBonus = m_relayPriorityBonusCapBits;
    }

    score += priorityBonus;
  }

  uint64_t distanceBonus = 0ull;
  if (m_enableRelayDistanceBias)
  {
    distanceBonus = static_cast<uint64_t>(std::llround(
        m_relayDistanceBiasFrac *
        hopNorm *
        static_cast<double>(baseScore)));

    if (distanceBonus > m_relayDistanceBonusCapBits)
    {
      distanceBonus = m_relayDistanceBonusCapBits;
    }

    score += distanceBonus;
  }

  // ------------------------------------------------------------
  // 3) Starvation-age bonus
  // ------------------------------------------------------------
  const double nowSec = Simulator::Now().GetSeconds();
  double lastHelpSec = -1.0;

  auto itAssist = m_lastRelayAssistSec.find(relayDstKmNodeId);
  if (itAssist != m_lastRelayAssistSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itAssist->second);
  }

  auto itBorrow = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (itBorrow != m_lastRelayBorrowSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itBorrow->second);
  }

  uint64_t starvationBonus = 0ull;
  if (m_enableRelayFairness)
  {
    double ageSec = nowSec;
    if (lastHelpSec >= 0.0)
    {
      ageSec = nowSec - lastHelpSec;
      if (ageSec < 0.0)
      {
        ageSec = 0.0;
      }
    }

    starvationBonus =
        static_cast<uint64_t>(std::llround(
            ageSec * double(m_relayStarvationBonusBitsPerSec)));

    if (starvationBonus > m_relayStarvationBonusCapBits)
    {
      starvationBonus = m_relayStarvationBonusCapBits;
    }

    score += starvationBonus;
  }

  // ------------------------------------------------------------
  // 4) Optional local starvation debt
  // ------------------------------------------------------------
  uint64_t debtBonus = 0ull;
  if (m_enableRelayFlowDebt)
  {
    const uint64_t debtBits = GetRelayFlowDebtBitsForDst(relayDstKmNodeId);
    debtBonus =
        static_cast<uint64_t>(std::llround(
            m_relayFlowDebtWeightFrac * static_cast<double>(debtBits)));
    score += debtBonus;
  }

  // ------------------------------------------------------------
  // 5) Optional downstream urgency
  // ------------------------------------------------------------
  uint64_t remoteBonus = 0ull;
  if (m_enableRelayUrgencyExchange)
  {
    const uint64_t remoteUrgencyBits =
        PeekRemoteRelayUrgencyBits(relayDstKmNodeId);

    remoteBonus =
        static_cast<uint64_t>(std::llround(
            m_remoteRelayUrgencyWeightFrac *
            static_cast<double>(remoteUrgencyBits)));

    score += remoteBonus;
  }

  // ------------------------------------------------------------
  // 6) Cooldown-aware recent-help penalty
  // ------------------------------------------------------------
  uint64_t recentPenalty = 0ull;
  if (m_relayRecentHelpPenaltyFrac > 0.0 &&
      m_relayBorrowCooldownSec > 0.0 &&
      lastHelpSec >= 0.0)
  {
    double recentAgeSec = nowSec - lastHelpSec;
    if (recentAgeSec < 0.0)
    {
      recentAgeSec = 0.0;
    }

    if (recentAgeSec < m_relayBorrowCooldownSec)
    {
      const double freshness =
          1.0 - (recentAgeSec / m_relayBorrowCooldownSec);

      recentPenalty =
          static_cast<uint64_t>(std::llround(
              freshness *
              m_relayRecentHelpPenaltyFrac *
              static_cast<double>(score)));

      if (recentPenalty >= score)
      {
        score = 0ull;
      }
      else
      {
        score -= recentPenalty;
      }
    }
  }

  // ------------------------------------------------------------
  // 7) Penalize already dominant branch itself
  // ------------------------------------------------------------
  uint64_t dominantPenalty = 0ull;
  if (m_enableDominantFlowGuard)
  {
    const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
    const double recentShare   = GetRecentBorrowShare(relayDstKmNodeId, nextHop);

    if (dominantDst != 0 &&
        relayDstKmNodeId == dominantDst &&
        recentShare >= m_relayRecentBorrowShareCap)
    {
      const uint64_t penalizedScore =
          static_cast<uint64_t>(std::llround(
              double(score) * m_relayDominantPenaltyFrac));

      if (penalizedScore <= score)
      {
        dominantPenalty = score - penalizedScore;
        score = penalizedScore;
      }
    }
  }

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-SCORE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " deficit=" << deficit
                  << " relayCapBits=" << relayCapBits
                  << " offeredRate=" << myRate
                  << " deficitNorm=" << deficitNorm
                  << " rateNorm=" << rateNorm
                  << " baseDeficitScore=" << baseDeficitScore
                  << " baseHybridScore=" << baseHybridScore
                  << " prio=" << myPrio
                  << " prioNorm=" << prioNorm
                  << " hop=" << myHop
                  << " hopNorm=" << hopNorm
                  << " priorityBonus=" << priorityBonus
                  << " distanceBonus=" << distanceBonus
                  << " starvationBonus=" << starvationBonus
                  << " debtBonus=" << debtBonus
                  << " remoteBonus=" << remoteBonus
                  << " recentPenalty=" << recentPenalty
                  << " dominantPenalty=" << dominantPenalty
                  << " finalScore=" << score);
  }

  return static_cast<uint32_t>(score);
}


uint32_t
QKDKeyManagerSystemApplication::GetSiblingMaxDeficitBits(uint32_t relayDstKmNodeId,
                                                         uint32_t nextHop) const
{
  uint32_t best = 0;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;

    if (!cand) continue;
    if (candDst == relayDstKmNodeId) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry conn = GetController()->GetRoute(candDst);
    if (conn.GetNextHop() != nextHop) continue;

    best = std::max(best, GetRelayDeficitBits(candDst));
  }

  return best;
}

bool
QKDKeyManagerSystemApplication::PassAsymmetryTrigger(uint32_t relayDstKmNodeId,
                                                     uint32_t nextHop) const
{
  if (!m_enableAsymmetryTrigger)
  {
    return true;
  }

  auto it = m_keys_enc.find(relayDstKmNodeId);
  if (it == m_keys_enc.end() || !it->second)
  {
    return false;
  }

  Ptr<SBuffer> sb = it->second;
  const uint32_t myDeficit = GetRelayDeficitBits(relayDstKmNodeId);
  const uint32_t myCap     = sb->GetMmax();

  const double myDeficitFrac =
      (myCap > 0) ? (double(myDeficit) / double(myCap)) : 0.0;

  if (myDeficitFrac < m_relayAsymmetryMinDeficitFrac)
  {
    if (m_enableRelayScoreDebugLog)
    {
      NS_LOG_UNCOND("[A18-ASYM] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << relayDstKmNodeId
                    << " myDeficit=" << myDeficit
                    << " myCap=" << myCap
                    << " myDeficitFrac=" << myDeficitFrac
                    << " siblingMaxDef=NA"
                    << " gapBits=NA"
                    << " decision=fail_min_deficit_frac");
    }
    return false;
  }

  const uint32_t siblingMaxDef = GetSiblingMaxDeficitBits(relayDstKmNodeId, nextHop);
  if (siblingMaxDef == 0)
  {
    if (m_enableRelayScoreDebugLog)
    {
      NS_LOG_UNCOND("[A18-ASYM] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << relayDstKmNodeId
                    << " myDeficit=" << myDeficit
                    << " myCap=" << myCap
                    << " myDeficitFrac=" << myDeficitFrac
                    << " siblingMaxDef=0"
                    << " gapBits=0"
                    << " decision=pass_no_sibling");
    }
    return true;
  }

  const uint32_t minGapBits =
      (m_relayAsymmetryMinGapBits > 0)
          ? m_relayAsymmetryMinGapBits
          : (2u * sb->GetKeySize());

  const uint32_t gapBits =
      (myDeficit > siblingMaxDef) ? (myDeficit - siblingMaxDef) : 0u;

  const bool strongDominance =
      (double(myDeficit) >= m_relayAsymmetryMinRatio * double(siblingMaxDef));

  const bool enoughGap =
      (gapBits >= minGapBits);

  // New conservative relaxation:
  // admit contenders that are close to the strongest sibling, so the
  // candidate set is not emptied too aggressively before score selection.
  static constexpr double kNearTopFrac = 0.85;
  const bool nearTopContender =
      (double(myDeficit) >= kNearTopFrac * double(siblingMaxDef));

  // Preserve currently leased winner if any.
  const uint32_t activeWinner = PeekActiveBorrowWinnerForNextHop(nextHop);
  const bool keepActiveWinner =
      (activeWinner != 0 && activeWinner == relayDstKmNodeId);

  const bool pass =
      strongDominance ||
      enoughGap ||
      nearTopContender ||
      keepActiveWinner;

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-ASYM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " myDeficit=" << myDeficit
                  << " myCap=" << myCap
                  << " myDeficitFrac=" << myDeficitFrac
                  << " siblingMaxDef=" << siblingMaxDef
                  << " minGapBits=" << minGapBits
                  << " gapBits=" << gapBits
                  << " strongDominance=" << (strongDominance ? 1 : 0)
                  << " enoughGap=" << (enoughGap ? 1 : 0)
                  << " nearTopContender=" << (nearTopContender ? 1 : 0)
                  << " activeWinner=" << activeWinner
                  << " keepActiveWinner=" << (keepActiveWinner ? 1 : 0)
                  << " decision=" << (pass ? "pass" : "fail"));
  }

  return pass;
}

double
QKDKeyManagerSystemApplication::GetRecentBorrowShare(uint32_t relayDstKmNodeId,
                                                     uint32_t nextHop) const
{
  auto ws = m_recentBorrowWindowStartByNextHop.find(nextHop);
  if (ws == m_recentBorrowWindowStartByNextHop.end())
  {
    return 0.0;
  }

  const double age = Simulator::Now().GetSeconds() - ws->second;
  if (age > m_relayRecentBorrowWindowSec)
  {
    return 0.0;
  }

  uint64_t total = 0;
  uint64_t mine  = 0;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry conn = GetController()->GetRoute(candDst);
    if (conn.GetNextHop() != nextHop) continue;

    auto itBits = m_recentBorrowBitsByDst.find(candDst);
    const uint64_t bits = (itBits != m_recentBorrowBitsByDst.end()) ? itBits->second : 0ull;

    total += bits;
    if (candDst == relayDstKmNodeId)
    {
      mine = bits;
    }
  }

  return (total > 0) ? (double(mine) / double(total)) : 0.0;
}

uint32_t
QKDKeyManagerSystemApplication::PeekActiveBorrowWinnerForNextHop(uint32_t nextHop) const
{
  if (!m_enableRelayWinnerLease || nextHop == 0)
  {
    return 0;
  }

  auto itWinner = m_activeBorrowWinnerByNextHop.find(nextHop);
  if (itWinner == m_activeBorrowWinnerByNextHop.end())
  {
    return 0;
  }

  auto itUntil = m_activeBorrowWinnerUntilSecByNextHop.find(nextHop);
  if (itUntil == m_activeBorrowWinnerUntilSecByNextHop.end())
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  if (nowSec > itUntil->second)
  {
    return 0;
  }

  return itWinner->second;
}

void
QKDKeyManagerSystemApplication::ActivateBorrowWinnerLease(uint32_t nextHop,
                                                          uint32_t relayDstKmNodeId)
{
  if (!m_enableRelayWinnerLease || nextHop == 0 || relayDstKmNodeId == 0)
  {
    return;
  }

  const double nowSec = Simulator::Now().GetSeconds();

  m_activeBorrowWinnerByNextHop[nextHop] = relayDstKmNodeId;
  m_activeBorrowWinnerUntilSecByNextHop[nextHop] = nowSec + m_relayWinnerLeaseSec;

  NS_LOG_UNCOND("[A11-WINNER-LEASE] kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDstKmNodeId=" << relayDstKmNodeId
                << " until=" << (nowSec + m_relayWinnerLeaseSec));
}


uint32_t
QKDKeyManagerSystemApplication::PeekActiveRelayBorrowTicketForNextHop(uint32_t nextHop) const
{
  if (!m_enablePeriodicRelayBorrowTicket || nextHop == 0)
  {
    return 0;
  }

  auto it = m_relayBorrowTicketByNextHop.find(nextHop);
  if (it == m_relayBorrowTicketByNextHop.end())
  {
    return 0;
  }

  const RelayBorrowTicketState& ticket = it->second;
  if (ticket.relayDstKmNodeId == 0 || ticket.consumed)
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  if (nowSec > ticket.validUntilSec)
  {
    return 0;
  }

  return ticket.relayDstKmNodeId;
}

/*uint32_t
QKDKeyManagerSystemApplication::ArmRelayBorrowTicketForNextHop(uint32_t nextHop)
{
  if (!m_enablePeriodicRelayBorrowTicket || nextHop == 0)
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  RelayBorrowTicketState& ticket = m_relayBorrowTicketByNextHop[nextHop];

  // still-active unused ticket
  if (ticket.relayDstKmNodeId != 0 &&
      !ticket.consumed &&
      nowSec <= ticket.validUntilSec)
  {
    return ticket.relayDstKmNodeId;
  }

  // too early for a new ticket
  if (nowSec < ticket.nextIssueSec)
  {
    return 0;
  }

  uint32_t selectedDst = 0;

  if (m_enableRelayFixedWinnerDebug &&
    m_relayFixedWinnerDst != 0)
  {
      QKDLocationRegisterEntry winnerConn =
          GetController()->GetRoute(m_relayFixedWinnerDst);

      if (winnerConn.GetNextHop() == nextHop)
      {
        selectedDst = m_relayFixedWinnerDst;
      }
  }

  if (selectedDst == 0)
  {
    selectedDst = SelectRelayWinnerForNextHop(nextHop);
  }

  // Backpressure for path-consistent relay borrowing:
  // do not issue new upstream borrow tickets faster than the downstream
  // pipeline can realistically forward them.
  double effectiveIssuePeriodSec = m_periodicRelayBorrowTicketPeriodSec;

  if (m_enableRelayPathTargetPropagation)
  {
    effectiveIssuePeriodSec =
        std::max(m_periodicRelayBorrowTicketPeriodSec,
                 3.0 * m_relayFeederBorrowCooldownSec);
  }

  ticket.relayDstKmNodeId = selectedDst;
  ticket.validUntilSec = nowSec + effectiveIssuePeriodSec;
  ticket.nextIssueSec = nowSec + effectiveIssuePeriodSec;
  ticket.consumed = false;

  if (selectedDst != 0)
  {
    NS_LOG_UNCOND("[A18-TICKET-ARM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << selectedDst
                  << " issuePeriodSec=" << effectiveIssuePeriodSec
                  << " validUntil=" << ticket.validUntilSec
                  << " nextIssueAt=" << ticket.nextIssueSec);
  }
  else
  {
    NS_LOG_UNCOND("[A18-TICKET-NONE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " issuePeriodSec=" << effectiveIssuePeriodSec
                  << " nextIssueAt=" << ticket.nextIssueSec);
  }

  return selectedDst;
}*/


uint32_t
QKDKeyManagerSystemApplication::ArmRelayBorrowTicketForNextHop(uint32_t nextHop)
{
  if (!m_enablePeriodicRelayBorrowTicket || nextHop == 0)
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  RelayBorrowTicketState& ticket = m_relayBorrowTicketByNextHop[nextHop];

  // still-active unused feeder-local ticket
  if (ticket.relayDstKmNodeId != 0 &&
      !ticket.consumed &&
      nowSec <= ticket.validUntilSec)
  {
    return ticket.relayDstKmNodeId;
  }

  // A20/V1:
  // if an active path transaction already exists and this feeder belongs
  // to that winner path, continue the same path transaction here.
  const uint32_t pathTxnDst = GetActiveRelayPathTxnDstForNextHop(nextHop);

  NS_LOG_UNCOND("[A20-TICKET-DEBUG] kms=" << GetNode()->GetId()
              << " nextHop=" << nextHop
              << " pathTxnDst=" << pathTxnDst
              << " anyActivePathTxn=" << (HasAnyActiveRelayPathTxn() ? 1 : 0)
              << " activeAnyDst=" << GetAnyActiveRelayPathTxnDst()
              << " hasValidSourceHint=" << (HasValidSourceWinnerHint() ? 1 : 0)
              << " hintedDst="
              << ((m_enableSourceWinnerRecommendation && HasValidSourceWinnerHint())
                     ? m_activeSourceWinnerHint.winnerDstKmNodeId
                     : 0));

  double effectiveIssuePeriodSec = m_periodicRelayBorrowTicketPeriodSec;
  if (m_enableRelayPathTargetPropagation)
  {
    effectiveIssuePeriodSec =
        std::max(m_periodicRelayBorrowTicketPeriodSec,
                 3.0 * m_relayFeederBorrowCooldownSec);
  }

  if (pathTxnDst != 0)
  {
    ticket.relayDstKmNodeId = pathTxnDst;
    ticket.validUntilSec = nowSec + effectiveIssuePeriodSec;
    ticket.nextIssueSec = nowSec + effectiveIssuePeriodSec;
    ticket.consumed = false;

    NS_LOG_UNCOND("[A20-TICKET-ARM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << pathTxnDst
                  << " reason=path_txn_continue"
                  << " issuePeriodSec=" << effectiveIssuePeriodSec
                  << " validUntil=" << ticket.validUntilSec
                  << " nextIssueAt=" << ticket.nextIssueSec);

    return pathTxnDst;
  }

  // if ANY path transaction is already active, do not start a new one
  // anywhere until it finishes
  if (HasAnyActiveRelayPathTxn())
  {
    const uint32_t activeDst = GetAnyActiveRelayPathTxnDst();

    NS_LOG_UNCOND("[A20-TICKET-BLOCK] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " activeRelayDst=" << activeDst
                  << " reason=path_txn_already_active");

    return 0;
  }

  // too early for a new feeder ticket
  if (nowSec < ticket.nextIssueSec)
  {
    return 0;
  }

  uint32_t selectedDst = 0;
  std::string selectionReason = "none";

  // Only the coordinator/source may start a NEW path borrow transaction.
  // Downstream hops may only continue an already active one.
  if (!(m_enableSourceWinnerCoordinator ||
        (m_enableRelayFixedWinnerDebug && m_relayFixedWinnerDst != 0)))
  {
    const uint32_t hintedDst =
        (m_enableSourceWinnerRecommendation && HasValidSourceWinnerHint())
            ? GetSourcePreferredRelayWinnerForNextHop(nextHop)
            : 0u;

    if (hintedDst != 0 && HasRelayPathTxn(hintedDst))
    {
      ticket.relayDstKmNodeId = hintedDst;
      ticket.validUntilSec = nowSec + effectiveIssuePeriodSec;
      ticket.nextIssueSec = nowSec + effectiveIssuePeriodSec;
      ticket.consumed = false;

      NS_LOG_UNCOND("[A20-TICKET-ARM] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << hintedDst
                    << " reason=source_mirrored_path_txn"
                    << " issuePeriodSec=" << effectiveIssuePeriodSec
                    << " validUntil=" << ticket.validUntilSec
                    << " nextIssueAt=" << ticket.nextIssueSec);

      return hintedDst;
    }

    NS_LOG_UNCOND("[A20-TICKET-NONE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " reason=not_coordinator"
                  << " issuePeriodSec=" << effectiveIssuePeriodSec
                  << " nextIssueAt=" << ticket.nextIssueSec);
    return 0;
  }

  // 1) fixed debug pin
  if (m_enableRelayFixedWinnerDebug &&
      m_relayFixedWinnerDst != 0)
  {
    QKDLocationRegisterEntry winnerConn =
        GetController()->GetRoute(m_relayFixedWinnerDst);

    if (winnerConn.GetNextHop() == nextHop)
    {
      selectedDst = m_relayFixedWinnerDst;
      selectionReason = "fixed_debug";
    }
  }

  // 2) source-driven recommendation
  if (selectedDst == 0 &&
      m_enableSourceWinnerRecommendation &&
      HasValidSourceWinnerHint())
  {
      const uint32_t sourceRecommendedDst =
          GetSourcePreferredRelayWinnerForNextHop(nextHop);

      if (sourceRecommendedDst != 0)
      {
          selectedDst = sourceRecommendedDst;
          selectionReason = "source_recommendation";
      }
      else
      {
          selectionReason = "source_not_locally_eligible";
      }
  }

    // 3) In A20-PROBE mode, the source is not allowed to start a new
  // path transaction unless a path-feasible source winner exists.
  // This prevents the older local fallback from bypassing the probe result.
  if (selectedDst == 0 &&
      m_enableSourcePathFeasibilityProbe &&
      m_enableSourceWinnerRecommendation)
  {
      selectionReason = "probe_no_feasible_source_hint";
  }
  else if (selectedDst == 0 &&
           !(m_enableSourceWinnerRecommendation && HasValidSourceWinnerHint()))
  {
      selectedDst = SelectRelayWinnerForNextHop(nextHop);
      if (selectedDst != 0)
      {
          selectionReason = "local_fallback";
      }
  }

  ticket.relayDstKmNodeId = selectedDst;
  ticket.validUntilSec = nowSec + effectiveIssuePeriodSec;
  ticket.nextIssueSec = nowSec + effectiveIssuePeriodSec;
  ticket.consumed = false;

  if (selectedDst != 0)
  {
    Ptr<QBuffer> qBuffer = GetQBuffer(nextHop);
    NS_ASSERT(qBuffer);

    uint32_t seedPulseBits =
        (m_relayBorrowBatchCapBits > 0)
            ? m_relayBorrowBatchCapBits
            : qBuffer->GetKeySize();

    seedPulseBits -= (seedPulseBits % qBuffer->GetKeySize());
    if (seedPulseBits == 0)
    {
      seedPulseBits = qBuffer->GetKeySize();
    }

    if (m_enableRelayPathTargetPropagation &&
    !HasRelayPathTxn(selectedDst))
    {
      const uint64_t txId = AllocateRelayPathTxnId();

      ArmRelayPathTicket(selectedDst,
                        seedPulseBits,
                        m_relayFeederBorrowCooldownSec);

      StartRelayPathTxn(selectedDst,
                        seedPulseBits,
                        GetNode()->GetId(),
                        m_relayFeederBorrowCooldownSec,
                        txId,
                        GetNode()->GetId(),
                        0,
                        nextHop);

      NS_LOG_UNCOND("[A20-PATH-TXN-SOURCE-BEGIN] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << selectedDst
                    << " seedPulseBits=" << seedPulseBits
                    << " txId=" << txId
                    << " origin=" << GetNode()->GetId());
    }

    NS_LOG_UNCOND("[A20-TICKET-ARM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << selectedDst
                  << " reason=" << selectionReason
                  << " seedPulseBits=" << seedPulseBits
                  << " issuePeriodSec=" << effectiveIssuePeriodSec
                  << " validUntil=" << ticket.validUntilSec
                  << " nextIssueAt=" << ticket.nextIssueSec);
  }
  else
  {
    NS_LOG_UNCOND("[A20-TICKET-NONE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " reason=" << selectionReason
                  << " issuePeriodSec=" << effectiveIssuePeriodSec
                  << " nextIssueAt=" << ticket.nextIssueSec);
  }

  return selectedDst;
}





void
QKDKeyManagerSystemApplication::ConsumeRelayBorrowTicketForNextHop(uint32_t nextHop,
                                                                   uint32_t relayDstKmNodeId)
{
  if (!m_enablePeriodicRelayBorrowTicket || nextHop == 0)
  {
    return;
  }

  auto it = m_relayBorrowTicketByNextHop.find(nextHop);
  if (it == m_relayBorrowTicketByNextHop.end())
  {
    return;
  }

  RelayBorrowTicketState& ticket = it->second;

  if (ticket.relayDstKmNodeId == 0)
  {
    return;
  }

  if (relayDstKmNodeId != 0 && ticket.relayDstKmNodeId != relayDstKmNodeId)
  {
    return;
  }

  ticket.consumed = true;
  ticket.validUntilSec = Simulator::Now().GetSeconds();

  NS_LOG_UNCOND("[A18-TICKET-CONSUME] kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDst=" << ticket.relayDstKmNodeId
                << " nextIssueAt=" << ticket.nextIssueSec);
}


void
QKDKeyManagerSystemApplication::NoteSuccessfulBorrow(uint32_t relayDstKmNodeId,
                                                     uint32_t nextHop,
                                                     uint32_t grantedBits)
{
  const double now = Simulator::Now().GetSeconds();

  auto ws = m_recentBorrowWindowStartByNextHop.find(nextHop);
  if (ws == m_recentBorrowWindowStartByNextHop.end() ||
      (now - ws->second) > m_relayRecentBorrowWindowSec)
  {
    m_recentBorrowWindowStartByNextHop[nextHop] = now;

    for (const auto& kv : m_keys_enc)
    {
      const uint32_t candDst = kv.first;
      Ptr<SBuffer> cand = kv.second;
      if (!cand) continue;
      if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

      QKDLocationRegisterEntry conn = GetController()->GetRoute(candDst);
      if (conn.GetNextHop() == nextHop)
      {
        m_recentBorrowBitsByDst[candDst] = 0;
      }
    }
  }

    m_recentBorrowBitsByDst[relayDstKmNodeId] += grantedBits;
  m_lastRelayBorrowSec[relayDstKmNodeId] = now;
  m_lastFeederBorrowSec[nextHop] = now;

  m_lastRelayAssistSec[relayDstKmNodeId] = now;

  ReduceRelayFlowDebt(relayDstKmNodeId, grantedBits);
}

uint32_t
QKDKeyManagerSystemApplication::ApplyDominantFlowGuard(uint32_t relayDstKmNodeId,
                                                       uint32_t nextHop,
                                                       uint32_t keySizeBits,
                                                       uint32_t candidateBits) const
{
  if (!m_enableDominantFlowGuard || candidateBits == 0)
  {
    return candidateBits;
  }

  const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
  if (dominantDst == 0 || relayDstKmNodeId != dominantDst)
  {
    return candidateBits;
  }

  const double recentShare = GetRecentBorrowShare(relayDstKmNodeId, nextHop);
  if (recentShare < m_relayRecentBorrowShareCap)
  {
    return candidateBits;
  }

  // Dominant branch already monopolized recent guarded borrow:
  // allow at most one key in this action.
  return std::min(candidateBits, keySizeBits);
}

bool
QKDKeyManagerSystemApplication::PassRelayFeederCooldown(uint32_t nextHop) const
{
  if (m_relayFeederBorrowCooldownSec <= 0.0)
  {
    return true;
  }

  auto it = m_lastFeederBorrowSec.find(nextHop);
  if (it == m_lastFeederBorrowSec.end())
  {
    return true;
  }

  const double ageSec = Simulator::Now().GetSeconds() - it->second;
  return (ageSec >= m_relayFeederBorrowCooldownSec);
}


bool
QKDKeyManagerSystemApplication::HasRelayContenderOnNextHop(uint32_t nextHop) const
{
  if (nextHop == 0)
  {
    return false;
  }

  auto hasContenderInMap = [this, nextHop](const auto& bufferMap) -> bool
  {
    for (const auto& kv : bufferMap)
    {
      const uint32_t candDst = kv.first;
      Ptr<SBuffer> cand = kv.second;

      if (!cand)
      {
        continue;
      }

      if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
      {
        continue;
      }

      // Ignore already healthy relay buffers
      if (cand->GetState() == 0) // READY
      {
        continue;
      }

      QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
      if (candConn.GetNextHop() != nextHop)
      {
        continue;
      }

      return true;
    }

    return false;
  };

  // IMPORTANT:
  // LOCAL_FILL may run for either enc or dec direction.
  // Looking only into m_keys_enc is too narrow and can miss relay demand
  // on the opposite direction, which means LOCAL_FILL is not held even
  // though a relay contender already exists on the same feeder.
  if (hasContenderInMap(m_keys_enc))
  {
    return true;
  }

  if (hasContenderInMap(m_keys_dec))
  {
    return true;
  }

  return false;
}

bool
QKDKeyManagerSystemApplication::HasMultipleRelayContendersOnNextHop(uint32_t nextHop) const
{
  if (nextHop == 0)
  {
    return false;
  }

  uint32_t contenders = 0;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;

    if (!cand)
    {
      continue;
    }

    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
    {
      continue;
    }

    if (cand->GetState() == 0) // READY
    {
      continue;
    }

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop)
    {
      continue;
    }

    ++contenders;
    if (contenders >= 2)
    {
      return true;
    }
  }

  return false;
}

bool
QKDKeyManagerSystemApplication::UpdateRelayContentionEpoch(uint32_t nextHop)
{
  if (nextHop == 0)
  {
    return false;
  }

  if (!m_enableRelayContentionEpoch)
  {
    return true;
  }

  Ptr<QBuffer> feederQBuffer = GetQBuffer(nextHop);
  NS_ASSERT(feederQBuffer);

  const uint32_t qLevelBits = feederQBuffer->GetBitCount();
  const uint32_t qThrBits   = feederQBuffer->GetMthr();
  const uint32_t keySizeBits = feederQBuffer->GetKeySize();

  uint32_t enterBandBits = m_relayContentionEnterBandBits;
  if (enterBandBits == 0)
  {
    enterBandBits = keySizeBits;
  }

  uint32_t exitBandBits = m_relayContentionExitBandBits;
  if (exitBandBits == 0)
  {
    exitBandBits = 2 * keySizeBits;
  }

  const bool hasMultipleContenders =
      HasMultipleRelayContendersOnNextHop(nextHop);

  bool active = false;
  auto it = m_relayContentionActiveByNextHop.find(nextHop);
  if (it != m_relayContentionActiveByNextHop.end())
  {
    active = it->second;
  }

  const bool oldActive = active;

  if (!active)
  {
    if (hasMultipleContenders &&
        qLevelBits <= (qThrBits + enterBandBits))
    {
      active = true;
    }
  }
  else
  {
    if (!hasMultipleContenders ||
        qLevelBits >= (qThrBits + exitBandBits))
    {
      active = false;
    }
  }

  m_relayContentionActiveByNextHop[nextHop] = active;

  if (active != oldActive)
  {
    if (active)
    {
      NS_LOG_UNCOND("[A18-EPOCH-ENTER] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " qLevelBits=" << qLevelBits
                    << " qThrBits=" << qThrBits
                    << " enterBandBits=" << enterBandBits
                    << " contenders=" << (hasMultipleContenders ? 2 : 0));
    }
    else
    {
      NS_LOG_UNCOND("[A18-EPOCH-EXIT] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " qLevelBits=" << qLevelBits
                    << " qThrBits=" << qThrBits
                    << " exitBandBits=" << exitBandBits
                    << " hasMultipleContenders=" << (hasMultipleContenders ? 1 : 0));

      m_bootstrapRelayWinnerByNextHop.erase(nextHop);
    }
  }

  return active;
}



uint32_t
QKDKeyManagerSystemApplication::GetProtectedRelayWinnerForNextHop(uint32_t nextHop)
{
  if (nextHop == 0)
  {
    return 0;
  }

  // A16 path-wise fixed winner:
  // protect the fixed far flow on every KMS where its route uses this feeder nextHop.
  // Do NOT require a local RELAY_SBUFFER(finalDst) object here.
    // In clean ticket mode, fixed winner is used only when arming a ticket.
  // It must not behave as permanently protected flow.
  if (!m_enablePeriodicRelayBorrowTicket &&
      m_enableRelayFixedWinnerDebug &&
      m_relayFixedWinnerDst != 0)
  {
    QKDLocationRegisterEntry winnerConn =
        GetController()->GetRoute(m_relayFixedWinnerDst);

    if (winnerConn.GetNextHop() == nextHop)
    {
      return m_relayFixedWinnerDst;
    }

    return 0;
  }

  // Overlay mode:
  // protect only the currently active leased winner.
  // No pending borrow / assist / bootstrap should affect baseline behavior.
  if (m_enablePeriodicRelayWinnerOverlay)
  {
    return PeekActiveBorrowWinnerForNextHop(nextHop);
  }

  // A17:
  // Protect only a truly committed / in-flight winner, never a fresh candidate.
  // Order of trust:
  // 1) active winner lease
  // 2) armed guarded borrow waiting for fill response
  // 3) armed owner-assist / preposition pulse
  // 4) otherwise nobody is protected yet

  const uint32_t leasedWinnerDst = PeekActiveBorrowWinnerForNextHop(nextHop);
  if (leasedWinnerDst != 0)
  {
    return leasedWinnerDst;
  }

  auto borrowIt = m_pendingRelayBorrowFillByNextHop.find(nextHop);
  if (borrowIt != m_pendingRelayBorrowFillByNextHop.end() &&
      borrowIt->second.armed &&
      borrowIt->second.relayDstKmNodeId != 0)
  {
    return borrowIt->second.relayDstKmNodeId;
  }

  auto assistIt = m_relayOwnerAssistPendingByNextHop.find(nextHop);
  if (assistIt != m_relayOwnerAssistPendingByNextHop.end() &&
      assistIt->second.armed &&
      assistIt->second.relayDstKmNodeId != 0)
  {
    return assistIt->second.relayDstKmNodeId;
  }

  return 0;
}


uint32_t
QKDKeyManagerSystemApplication::GetRelayArbitrationWinnerForNextHop(uint32_t nextHop)
{
  if (nextHop == 0)
  {
    return 0;
  }

  // 1) committed / in-flight winner always has priority
  const uint32_t protectedWinnerDst =
      GetProtectedRelayWinnerForNextHop(nextHop);

  if (protectedWinnerDst != 0)
  {
    if (!m_enablePeriodicRelayWinnerOverlay &&
        !m_enablePeriodicRelayBorrowTicket)
    {
      m_bootstrapRelayWinnerByNextHop[nextHop] = protectedWinnerDst;
    }
    return protectedWinnerDst;
  }

  // 2) clean ticket mode
  if (m_enablePeriodicRelayBorrowTicket)
  {
    return ArmRelayBorrowTicketForNextHop(nextHop);
  }

  // 3) overlay mode
  if (m_enablePeriodicRelayWinnerOverlay)
  {
    const double nowSec = Simulator::Now().GetSeconds();

    auto itNext = m_periodicRelayWinnerNextElectionSecByNextHop.find(nextHop);
    if (itNext != m_periodicRelayWinnerNextElectionSecByNextHop.end() &&
        nowSec < itNext->second)
    {
      return 0;
    }

    const uint32_t selectedDst = SelectRelayWinnerForNextHop(nextHop);

    m_periodicRelayWinnerNextElectionSecByNextHop[nextHop] =
        nowSec + m_periodicRelayWinnerPeriodSec;

    if (selectedDst != 0)
    {
      ActivateBorrowWinnerLease(nextHop, selectedDst);

      NS_LOG_UNCOND("[A18-OVERLAY-WINNER-ARM] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << selectedDst
                    << " nextElectionAt=" << (nowSec + m_periodicRelayWinnerPeriodSec));
    }
    else
    {
      NS_LOG_UNCOND("[A18-OVERLAY-WINNER-NONE] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " nextElectionAt=" << (nowSec + m_periodicRelayWinnerPeriodSec));
    }

    return selectedDst;
  }

  // 4) A18 contention-epoch mode
  if (!UpdateRelayContentionEpoch(nextHop))
  {
    auto itBoot = m_bootstrapRelayWinnerByNextHop.find(nextHop);
    if (itBoot != m_bootstrapRelayWinnerByNextHop.end())
    {
      NS_LOG_UNCOND("[A18-WINNER-CLEAR] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " oldRelayDst=" << itBoot->second
                    << " reason=contention_epoch_off");

      m_bootstrapRelayWinnerByNextHop.erase(itBoot);
    }

    return 0;
  }

    const uint32_t sourceRecommendedDst =
    GetSourcePreferredRelayWinnerForNextHop(nextHop);

  // 1.5) valid source recommendation overrides fresh local election
  // during contention epoch, but only if it is locally eligible on this feeder.
  if (sourceRecommendedDst != 0 &&
      m_enableSourceWinnerRecommendation &&
      HasValidSourceWinnerHint())
  {
    if (!m_enablePeriodicRelayWinnerOverlay &&
        !m_enablePeriodicRelayBorrowTicket)
    {
      m_bootstrapRelayWinnerByNextHop[nextHop] = sourceRecommendedDst;
    }

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-USE] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " winnerDst=" << sourceRecommendedDst
                    << " mode=" << (m_activeSourceWinnerHint.strictMode ? "strict" : "advisory"));
    }

    return sourceRecommendedDst;
  }

  Ptr<QBuffer> gateQBuffer = GetQBuffer(nextHop);
  NS_ASSERT(gateQBuffer);

  const uint32_t qLevelGate = gateQBuffer->GetBitCount();
  const uint32_t qThrGate   = GetRelayActiveThresholdBits(nextHop);

  const uint32_t stickyBandBits =
      (m_relayContentionEnterBandBits > 0)
          ? m_relayContentionEnterBandBits
          : gateQBuffer->GetKeySize();

  const bool feederStillLow =
      (qLevelGate <= (qThrGate + stickyBandBits));

  auto isBootstrapStillValid = [this, nextHop, feederStillLow](uint32_t relayDst) -> bool
  {
    if (relayDst == 0)
    {
      return false;
    }

    auto it = m_keys_enc.find(relayDst);
    if (it == m_keys_enc.end() || !it->second)
    {
      return false;
    }

    Ptr<SBuffer> cand = it->second;

    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
    {
      return false;
    }

    QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDst);
    if (conn.GetNextHop() != nextHop)
    {
      return false;
    }

    // If there is already committed/pending work for this relay branch,
    // keep it sticky no matter what its temporary READY state is.
    auto borrowIt = m_pendingRelayBorrowFillByNextHop.find(nextHop);
    if (borrowIt != m_pendingRelayBorrowFillByNextHop.end() &&
        borrowIt->second.armed &&
        borrowIt->second.relayDstKmNodeId == relayDst)
    {
      return true;
    }

    auto assistIt = m_relayOwnerAssistPendingByNextHop.find(nextHop);
    if (assistIt != m_relayOwnerAssistPendingByNextHop.end() &&
        assistIt->second.armed &&
        assistIt->second.relayDstKmNodeId == relayDst)
    {
      return true;
    }

    // KEY FIX:
    // do not drop sticky winner immediately just because it is READY.
    // while feeder is still in low-contention band, keep the same owner.
    if (cand->GetState() == 0) // READY
    {
      return feederStillLow;
    }

    if (!PassRelayBorrowCooldown(relayDst))
    {
      return false;
    }

    return true;
  };

  auto itBoot = m_bootstrapRelayWinnerByNextHop.find(nextHop);
  if (itBoot != m_bootstrapRelayWinnerByNextHop.end())
  {
    if (isBootstrapStillValid(itBoot->second))
    {
      NS_LOG_UNCOND("[A18-WINNER-KEEP] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << itBoot->second
                    << " qLevelGate=" << qLevelGate
                    << " qThrGate=" << qThrGate
                    << " feederStillLow=" << (feederStillLow ? 1 : 0));
      return itBoot->second;
    }

    NS_LOG_UNCOND("[A18-WINNER-CLEAR] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " oldRelayDst=" << itBoot->second
                  << " qLevelGate=" << qLevelGate
                  << " qThrGate=" << qThrGate
                  << " feederStillLow=" << (feederStillLow ? 1 : 0)
                  << " reason=invalid_after_sticky_check");

    m_bootstrapRelayWinnerByNextHop.erase(itBoot);
  }

  const uint32_t selectedDst = SelectRelayWinnerForNextHop(nextHop);

  if (selectedDst != 0)
  {
    m_bootstrapRelayWinnerByNextHop[nextHop] = selectedDst;

    NS_LOG_UNCOND("[A18-WINNER-ARM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << selectedDst
                  << " qLevelGate=" << qLevelGate
                  << " qThrGate=" << qThrGate
                  << " feederStillLow=" << (feederStillLow ? 1 : 0));
  }

  return selectedDst;
}



/*uint32_t
QKDKeyManagerSystemApplication::GetRelayArbitrationWinnerForNextHop(uint32_t nextHop)
{
  if (nextHop == 0)
  {
    return 0;
  }

  // 1) committed / in-flight winner always has priority
  const uint32_t protectedWinnerDst =
      GetProtectedRelayWinnerForNextHop(nextHop);

  if (protectedWinnerDst != 0)
  {
      if (!m_enablePeriodicRelayWinnerOverlay &&
          !m_enablePeriodicRelayBorrowTicket)
      {
        m_bootstrapRelayWinnerByNextHop[nextHop] = protectedWinnerDst;
      }
      return protectedWinnerDst;
  }
  // Clean ticket mode:
  // one fresh ticket per period; no immediate lease, no permanent protection.
  if (m_enablePeriodicRelayBorrowTicket)
  {
    return ArmRelayBorrowTicketForNextHop(nextHop);
  }

  // Overlay mode:
  // keep baseline behavior intact and only every T seconds compute
  // one relay winner, which then gets a temporary lease.
  if (m_enablePeriodicRelayWinnerOverlay)
  {
    const double nowSec = Simulator::Now().GetSeconds();

    auto itNext = m_periodicRelayWinnerNextElectionSecByNextHop.find(nextHop);
    if (itNext != m_periodicRelayWinnerNextElectionSecByNextHop.end() &&
        nowSec < itNext->second)
    {
      return 0;
    }

    const uint32_t selectedDst = SelectRelayWinnerForNextHop(nextHop);

    m_periodicRelayWinnerNextElectionSecByNextHop[nextHop] =
        nowSec + m_periodicRelayWinnerPeriodSec;

    if (selectedDst != 0)
    {
      ActivateBorrowWinnerLease(nextHop, selectedDst);

      NS_LOG_UNCOND("[A18-OVERLAY-WINNER-ARM] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << selectedDst
                    << " nextElectionAt=" << (nowSec + m_periodicRelayWinnerPeriodSec));
    }
    else
    {
      NS_LOG_UNCOND("[A18-OVERLAY-WINNER-NONE] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " nextElectionAt=" << (nowSec + m_periodicRelayWinnerPeriodSec));
    }

    return selectedDst;
  }

  // A18:
  // do not select a relay winner globally or all the time.
  // Select only during feeder-local contention epoch.
  if (!UpdateRelayContentionEpoch(nextHop))
  {
    m_bootstrapRelayWinnerByNextHop.erase(nextHop);
    return 0;
  }

  auto isBootstrapStillValid = [this, nextHop](uint32_t relayDst) -> bool
  {
    if (relayDst == 0)
    {
      return false;
    }

    auto it = m_keys_enc.find(relayDst);
    if (it == m_keys_enc.end() || !it->second)
    {
      return false;
    }

    Ptr<SBuffer> cand = it->second;

    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
    {
      return false;
    }

    if (cand->GetState() == 0) // READY
    {
      return false;
    }

    QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDst);
    if (conn.GetNextHop() != nextHop)
    {
      return false;
    }

    return true;
  };

  // 2) during contention epoch reuse sticky winner while still valid
  auto itBoot = m_bootstrapRelayWinnerByNextHop.find(nextHop);
  if (itBoot != m_bootstrapRelayWinnerByNextHop.end())
  {
    if (isBootstrapStillValid(itBoot->second))
    {
      return itBoot->second;
    }

    NS_LOG_UNCOND("[A18-WINNER-CLEAR] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " oldRelayDst=" << itBoot->second
                  << " reason=invalid_or_ready");

    m_bootstrapRelayWinnerByNextHop.erase(itBoot);
  }

  // 3) new contention epoch or cleared sticky winner -> pick best local contender
  const uint32_t selectedDst = SelectRelayWinnerForNextHop(nextHop);

  if (selectedDst != 0)
  {
    m_bootstrapRelayWinnerByNextHop[nextHop] = selectedDst;

    NS_LOG_UNCOND("[A18-WINNER-ARM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << selectedDst);
  }

  return selectedDst;
}*/

//old
/*
uint32_t
QKDKeyManagerSystemApplication::GetRelayArbitrationWinnerForNextHop(uint32_t nextHop)
{
  if (nextHop == 0)
  {
    return 0;
  }

  // 1) committed / in-flight winner always has priority
  const uint32_t protectedWinnerDst =
      GetProtectedRelayWinnerForNextHop(nextHop);

  if (protectedWinnerDst != 0)
  {
    m_bootstrapRelayWinnerByNextHop[nextHop] = protectedWinnerDst;
    return protectedWinnerDst;
  }

  auto isBootstrapStillValid = [this, nextHop](uint32_t relayDst) -> bool
  {
    if (relayDst == 0)
    {
      return false;
    }

    auto it = m_keys_enc.find(relayDst);
    if (it == m_keys_enc.end() || !it->second)
    {
      return false;
    }

    Ptr<SBuffer> cand = it->second;

    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
    {
      return false;
    }

    // bootstrap winner must still need help
    if (cand->GetState() == 0) // READY
    {
      return false;
    }

    QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDst);
    if (conn.GetNextHop() != nextHop)
    {
      return false;
    }

    return true;
  };

  // 2) reuse sticky bootstrap winner while it is still valid
  auto itBoot = m_bootstrapRelayWinnerByNextHop.find(nextHop);
  if (itBoot != m_bootstrapRelayWinnerByNextHop.end())
  {
    if (isBootstrapStillValid(itBoot->second))
    {
      return itBoot->second;
    }

    NS_LOG_UNCOND("[A17-BOOTSTRAP-CLEAR] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " oldRelayDst=" << itBoot->second
                  << " reason=invalid_or_ready");

    m_bootstrapRelayWinnerByNextHop.erase(itBoot);
  }

  // 3) no committed winner and no valid sticky bootstrap -> pick one candidate
  const uint32_t selectedDst = SelectRelayWinnerForNextHop(nextHop);

  if (selectedDst != 0)
  {
    m_bootstrapRelayWinnerByNextHop[nextHop] = selectedDst;

    NS_LOG_UNCOND("[A17-BOOTSTRAP-ARM] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << selectedDst);
  }

  return selectedDst;
}
*/



/*uint32_t
QKDKeyManagerSystemApplication::SelectRelayWinnerForNextHop(uint32_t nextHop)
{
  uint32_t bestDst     = 0;
  uint32_t bestScore   = 0;
  uint32_t bestDeficit = 0;

  std::vector<uint32_t> randomCandidates;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;

    if (!cand)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=null_buffer");
      }
      continue;
    }

    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=not_relay_sbuffer"
                      << " type=" << static_cast<int>(cand->GetType()));
      }
      continue;
    }

    // Ignore already healthy relay buffers
    if (cand->GetState() == 0) // READY
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=state_ready"
                      << " state=" << cand->GetState());
      }
      continue;
    }

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=nextHop_mismatch"
                      << " candNextHop=" << candConn.GetNextHop());
      }
      continue;
    }

    if (!PassRelayBorrowCooldown(candDst))
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=cooldown_block");
      }
      continue;
    }

    if (m_enableAsymmetryTrigger && !PassAsymmetryTrigger(candDst, nextHop))
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=asymmetry_fail");
      }
      continue;
    }

    if (m_enableRelayRandomSelection)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-OK] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " mode=random");
      }

      randomCandidates.push_back(candDst);
      continue;
    }

    const uint32_t candDeficit = GetRelayDeficitBits(candDst);
    const uint32_t candScore   = GetRelaySelectionScoreBits(candDst);

    if (candDeficit == 0)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=zero_deficit"
                      << " candDeficit=" << candDeficit
                      << " candScore=" << candScore);
      }
      continue;
    }

    if (candScore == 0)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=zero_score"
                      << " candDeficit=" << candDeficit
                      << " candScore=" << candScore);
      }
      continue;
    }

    if (m_enableRelayScoreDebugLog)
    {
      NS_LOG_UNCOND("[A18-CAND] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << candDst
                    << " candDeficit=" << candDeficit
                    << " candScore=" << candScore);
    }

    if (candScore > bestScore ||
        (candScore == bestScore && candDeficit > bestDeficit) ||
        (candScore == bestScore && candDeficit == bestDeficit &&
         (bestDst == 0 || candDst < bestDst)))
    {
      bestScore   = candScore;
      bestDeficit = candDeficit;
      bestDst     = candDst;
    }
  }

  if (m_enableRelayRandomSelection)
  {
    if (randomCandidates.empty())
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-WINNER-SCORE] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " bestDst=0"
                      << " bestScore=0"
                      << " bestDeficit=0"
                      << " reason=no_random_candidates");
      }
      return 0;
    }

    const uint32_t idx =
        m_relayWinnerUniformRv->GetInteger(0, randomCandidates.size() - 1);

    const uint32_t selected = randomCandidates[idx];

    if (m_enableRelayScoreDebugLog)
    {
      NS_LOG_UNCOND("[A18-WINNER-SCORE] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " bestDst=" << selected
                    << " bestScore=RANDOM"
                    << " bestDeficit=RANDOM");
    }

    return selected;
  }

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-WINNER-SCORE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " bestDst=" << bestDst
                  << " bestScore=" << bestScore
                  << " bestDeficit=" << bestDeficit);
  }

  return bestDst;
}*/


uint32_t
QKDKeyManagerSystemApplication::SelectRelayWinnerForNextHop(uint32_t nextHop)
{
  uint32_t bestDst     = 0;
  uint32_t bestScore   = 0;
  uint32_t bestDeficit = 0;

  std::vector<uint32_t> randomCandidates;

  // Soft-admission for READY relay branches:
  // do not remove them completely from the candidate set,
  // just penalize them strongly so they lose unless they are
  // clearly the right protected branch.
  static constexpr double kReadyScorePenaltyFrac = 0.35;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;

    if (!cand)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=null_buffer");
      }
      continue;
    }

    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=not_relay_sbuffer"
                      << " type=" << static_cast<int>(cand->GetType()));
      }
      continue;
    }

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=nextHop_mismatch"
                      << " candNextHop=" << candConn.GetNextHop());
      }
      continue;
    }

    if (!PassRelayBorrowCooldown(candDst))
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=cooldown_block");
      }
      continue;
    }

    if (m_enableAsymmetryTrigger && !PassAsymmetryTrigger(candDst, nextHop))
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=asymmetry_fail");
      }
      continue;
    }

    if (m_enableRelayRandomSelection)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-OK] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " mode=random");
      }

      randomCandidates.push_back(candDst);
      continue;
    }

    const bool isReady = (cand->GetState() == 0); // READY

    const uint32_t candDeficit = GetRelayDeficitBits(candDst);
    uint32_t candScore         = GetRelaySelectionScoreBits(candDst);

    if (candDeficit == 0)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=zero_deficit"
                      << " candDeficit=" << candDeficit
                      << " candScore=" << candScore
                      << " state=" << cand->GetState());
      }
      continue;
    }

    // Soft penalty instead of hard skip for READY relay branches.
    if (isReady)
    {
      candScore = static_cast<uint32_t>(
          std::llround(double(candScore) * kReadyScorePenaltyFrac));
    }

    if (candScore == 0)
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-CAND-SKIP] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " relayDst=" << candDst
                      << " reason=zero_score"
                      << " candDeficit=" << candDeficit
                      << " candScore=" << candScore
                      << " state=" << cand->GetState());
      }
      continue;
    }

    if (m_enableRelayScoreDebugLog)
    {
      NS_LOG_UNCOND("[A18-CAND] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " relayDst=" << candDst
                    << " candDeficit=" << candDeficit
                    << " candScore=" << candScore
                    << " state=" << cand->GetState()
                    << " readyPenaltyApplied=" << (isReady ? 1 : 0));
    }

    if (candScore > bestScore ||
        (candScore == bestScore && candDeficit > bestDeficit) ||
        (candScore == bestScore && candDeficit == bestDeficit &&
         (bestDst == 0 || candDst < bestDst)))
    {
      bestScore   = candScore;
      bestDeficit = candDeficit;
      bestDst     = candDst;
    }
  }

  if (m_enableRelayRandomSelection)
  {
    if (randomCandidates.empty())
    {
      if (m_enableRelayScoreDebugLog)
      {
        NS_LOG_UNCOND("[A18-WINNER-SCORE] kms=" << GetNode()->GetId()
                      << " nextHop=" << nextHop
                      << " bestDst=0"
                      << " bestScore=0"
                      << " bestDeficit=0"
                      << " reason=no_random_candidates");
      }
      return 0;
    }

    const uint32_t idx =
        m_relayWinnerUniformRv->GetInteger(0, randomCandidates.size() - 1);

    const uint32_t selected = randomCandidates[idx];

    if (m_enableRelayScoreDebugLog)
    {
      NS_LOG_UNCOND("[A18-WINNER-SCORE] kms=" << GetNode()->GetId()
                    << " nextHop=" << nextHop
                    << " bestDst=" << selected
                    << " bestScore=RANDOM"
                    << " bestDeficit=RANDOM");
    }

    return selected;
  }

  if (m_enableRelayScoreDebugLog)
  {
    NS_LOG_UNCOND("[A18-WINNER-SCORE] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " bestDst=" << bestDst
                  << " bestScore=" << bestScore
                  << " bestDeficit=" << bestDeficit);
  }

  return bestDst;
}




void
QKDKeyManagerSystemApplication::SetRelayFlowProfile(uint32_t relayDstKmNodeId,
                                                    uint32_t offeredRateBps,
                                                    uint32_t priority)
{
  m_relayOfferedRateBps[relayDstKmNodeId] = std::max<uint32_t>(1u, offeredRateBps);
  m_relayPriority[relayDstKmNodeId]       = std::max<uint32_t>(1u, priority);

  NS_LOG_UNCOND("[A5.2 profile] kmsNode=" << GetNode()->GetId()
                << " relayDstKmNodeId=" << relayDstKmNodeId
                << " offeredRateBps=" << offeredRateBps
                << " priority=" << priority);

  std::cout << "[A5.2 profile] kmsNode=" << GetNode()->GetId()
            << " relayDstKmNodeId=" << relayDstKmNodeId
            << " offeredRateBps=" << offeredRateBps
            << " priority=" << priority
            << std::endl;
}


void
QKDKeyManagerSystemApplication::SetP2AppProfile(uint32_t relayDstKmNodeId,
                                                const std::string& appId,
                                                uint32_t offeredRateBps,
                                                uint32_t priority)
{
  if (relayDstKmNodeId == 0 || appId.empty())
  {
    return;
  }

  m_p2ConfiguredRateByRelayDstApp[relayDstKmNodeId][appId] =
      std::max<uint32_t>(1u, offeredRateBps);

  m_p2PriorityByRelayDstApp[relayDstKmNodeId][appId] =
      std::max<uint32_t>(1u, priority);

  NS_LOG_UNCOND("[P2-PROFILE] kms=" << GetNode()->GetId()
                << " dstKm=" << relayDstKmNodeId
                << " appId=" << appId
                << " rate=" << offeredRateBps
                << " priority=" << priority);
}

bool
QKDKeyManagerSystemApplication::HasValidSourceWinnerHint() const
{
  if (!m_enableSourceWinnerRecommendation)
  {
    return false;
  }

  if (!m_activeSourceWinnerHint.valid)
  {
    return false;
  }

  if (m_activeSourceWinnerHint.winnerDstKmNodeId == 0)
  {
    return false;
  }

  return Simulator::Now().GetSeconds() <= m_activeSourceWinnerHint.validUntilSec;
}

/*
double
QKDKeyManagerSystemApplication::GetSourceGlobalWinnerScore(uint32_t relayDstKmNodeId) const
{
  if (relayDstKmNodeId == 0)
  {
    return 0.0;
  }

  uint32_t myRate = 1u;
  auto rIt = m_relayOfferedRateBps.find(relayDstKmNodeId);
  if (rIt != m_relayOfferedRateBps.end())
  {
    myRate = std::max<uint32_t>(1u, rIt->second);
  }

  uint32_t myPrio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    myPrio = std::max<uint32_t>(1u, pIt->second);
  }

  const uint32_t myHop =
      std::max<uint32_t>(1u, GetController()->GetRoute(relayDstKmNodeId).GetHop());

  double maxRate = double(myRate);
  double maxPrio = double(myPrio);
  double maxHop  = double(myHop);

  for (const auto& kv : m_relayOfferedRateBps)
  {
    const uint32_t candDst = kv.first;
    const uint32_t candRate = std::max<uint32_t>(1u, kv.second);

    uint32_t candPrio = 1u;
    auto cp = m_relayPriority.find(candDst);
    if (cp != m_relayPriority.end())
    {
      candPrio = std::max<uint32_t>(1u, cp->second);
    }

    const uint32_t candHop =
        std::max<uint32_t>(1u, GetController()->GetRoute(candDst).GetHop());

    maxRate = std::max(maxRate, double(candRate));
    maxPrio = std::max(maxPrio, double(candPrio));
    maxHop  = std::max(maxHop,  double(candHop));
  }

  const double rateNorm = double(myRate) / std::max(1.0, maxRate);
  const double prioNorm = double(myPrio) / std::max(1.0, maxPrio);
  const double hopNorm  = double(myHop)  / std::max(1.0, maxHop);

  // V1 global score:
  // 40% rate pressure + 25% administrative priority + 35% path disadvantage
  return (0.40 * rateNorm) +
         (0.25 * prioNorm) +
         (0.35 * hopNorm);
}
*/

double
QKDKeyManagerSystemApplication::GetSourcePathFeasibilityFactor(uint32_t relayDstKmNodeId) const
{
  if (!m_enableSourcePathFeedbackFactor || relayDstKmNodeId == 0)
  {
    return 1.0;
  }

  auto it = m_sourcePathFeedbackByDst.find(relayDstKmNodeId);
  if (it == m_sourcePathFeedbackByDst.end() || !it->second.initialized)
  {
    return 1.0;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  const SourcePathFeedbackState& fb = it->second;

  if (m_sourcePathFeedbackTtlSec > 0.0 &&
      nowSec > fb.lastUpdateSec + m_sourcePathFeedbackTtlSec)
  {
    return 1.0;
  }

  const double floor =
      A20Clamp01(m_sourcePathFeedbackFloor);

  return std::max(floor, A20Clamp01(fb.pathFeasibility));
}

void
QKDKeyManagerSystemApplication::UpdateSourcePathFeedback(uint32_t relayDstKmNodeId,
                                                         bool success,
                                                         uint32_t committedBits,
                                                         uint64_t txId,
                                                         const std::string& reason)
{
  if (!m_enableRelayPathTargetPropagation ||
      relayDstKmNodeId == 0)
  {
    return;
  }

  uint32_t capBits = m_relayBorrowBatchCapBits;

  if (capBits == 0)
  {
    Ptr<SBuffer> sb = GetSBuffer(relayDstKmNodeId, "enc");
    if (sb)
    {
      capBits = sb->GetKeySize();
    }
  }

  if (capBits == 0)
  {
    capBits = std::max<uint32_t>(1u, committedBits);
  }

  double feasibility = 0.0;

  if (success)
  {
    feasibility =
        A20Clamp01(static_cast<double>(committedBits) /
                   static_cast<double>(std::max<uint32_t>(1u, capBits)));
  }

  auto& fb = m_sourcePathFeedbackByDst[relayDstKmNodeId];

  fb.initialized = true;
  fb.lastUpdateSec = Simulator::Now().GetSeconds();
  fb.lastSuccess = success;
  fb.lastTxId = txId;
  fb.lastCommittedBits = committedBits;
  fb.lastCapBits = capBits;
  fb.pathFeasibility = feasibility;
  fb.lastReason = reason;

  if (success)
  {
    fb.successCount += 1;
  }
  else
  {
    fb.failCount += 1;
  }

  NS_LOG_UNCOND("[A20-PATH-FEEDBACK] kms=" << GetNode()->GetId()
                << " relayDst=" << relayDstKmNodeId
                << " txId=" << txId
                << " success=" << (success ? 1 : 0)
                << " committedBits=" << committedBits
                << " capBits=" << capBits
                << " pathFeasibility=" << fb.pathFeasibility
                << " appliedFactor=" << GetSourcePathFeasibilityFactor(relayDstKmNodeId)
                << " reason=" << reason
                << " successCount=" << fb.successCount
                << " failCount=" << fb.failCount);
}

double
QKDKeyManagerSystemApplication::GetSourceGlobalWinnerScore(uint32_t relayDstKmNodeId) const
{
  if (relayDstKmNodeId == 0)
  {
    return 0.0;
  }

  // If disabled, keep the older V1 source score for A/B comparison.
  if (!m_enableSourceNeedScore)
  {
    uint32_t myRate = 1u;
    auto rIt = m_relayOfferedRateBps.find(relayDstKmNodeId);
    if (rIt != m_relayOfferedRateBps.end())
    {
      myRate = std::max<uint32_t>(1u, rIt->second);
    }

    uint32_t myPrio = 1u;
    auto pIt = m_relayPriority.find(relayDstKmNodeId);
    if (pIt != m_relayPriority.end())
    {
      myPrio = std::max<uint32_t>(1u, pIt->second);
    }

    const uint32_t myHop =
        std::max<uint32_t>(1u, GetController()->GetRoute(relayDstKmNodeId).GetHop());

    double maxRate = double(myRate);
    double maxPrio = double(myPrio);
    double maxHop  = double(myHop);

    for (const auto& kv : m_relayOfferedRateBps)
    {
      const uint32_t candDst = kv.first;
      const uint32_t candRate = std::max<uint32_t>(1u, kv.second);

      uint32_t candPrio = 1u;
      auto cp = m_relayPriority.find(candDst);
      if (cp != m_relayPriority.end())
      {
        candPrio = std::max<uint32_t>(1u, cp->second);
      }

      const uint32_t candHop =
          std::max<uint32_t>(1u, GetController()->GetRoute(candDst).GetHop());

      maxRate = std::max(maxRate, double(candRate));
      maxPrio = std::max(maxPrio, double(candPrio));
      maxHop  = std::max(maxHop,  double(candHop));
    }

    const double rateNorm = double(myRate) / std::max(1.0, maxRate);
    const double prioNorm = double(myPrio) / std::max(1.0, maxPrio);
    const double hopNorm  = double(myHop)  / std::max(1.0, maxHop);

    return (0.40 * rateNorm) +
           (0.25 * prioNorm) +
           (0.35 * hopNorm);
  }

  /*const uint32_t myDeficit = GetRelayDeficitBits(relayDstKmNodeId);
  if (myDeficit == 0)
  {
    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[A20-NEED-SCORE] t=" << Simulator::Now().GetSeconds()
              << " kms=" << GetNode()->GetId()
                    << " relayDst=" << relayDstKmNodeId
                    << " reason=zero_deficit"
                    << " finalScore=0");
    }

    return 0.0;
  }*/

  const uint32_t myDeficit = GetRelayDeficitBits(relayDstKmNodeId);

  if (myDeficit == 0 && m_enableSourceWinnerDebugLog)
  {
    NS_LOG_UNCOND("[A20-NEED-SCORE-ZERO-DEFICIT-NONFATAL] t="
                  << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " relayDst=" << relayDstKmNodeId
                  << " deficitBits=0"
                  << " action=continue_score_without_deficit_term");
  }

  uint32_t myRate = 1u;
  auto rIt = m_relayOfferedRateBps.find(relayDstKmNodeId);
  if (rIt != m_relayOfferedRateBps.end())
  {
    myRate = std::max<uint32_t>(1u, rIt->second);
  }

  uint32_t myPrio = 1u;
  auto pIt = m_relayPriority.find(relayDstKmNodeId);
  if (pIt != m_relayPriority.end())
  {
    myPrio = std::max<uint32_t>(1u, pIt->second);
  }

  const uint32_t myHop =
      std::max<uint32_t>(1u, GetController()->GetRoute(relayDstKmNodeId).GetHop());

  double maxDeficit = double(myDeficit);
  double maxRate = double(myRate);
  double maxPrio = double(myPrio);
  double maxHop = double(myHop);

  for (const auto& kv : m_relayOfferedRateBps)
  {
    const uint32_t candDst = kv.first;

    const uint32_t candDeficit = GetRelayDeficitBits(candDst);

    const uint32_t candRate =
        std::max<uint32_t>(1u, kv.second);

    uint32_t candPrio = 1u;
    auto cp = m_relayPriority.find(candDst);
    if (cp != m_relayPriority.end())
    {
      candPrio = std::max<uint32_t>(1u, cp->second);
    }

    const uint32_t candHop =
        std::max<uint32_t>(1u, GetController()->GetRoute(candDst).GetHop());

    maxDeficit = std::max(maxDeficit, double(candDeficit));
    maxRate = std::max(maxRate, double(candRate));
    maxPrio = std::max(maxPrio, double(candPrio));
    maxHop = std::max(maxHop, double(candHop));
  }

  const double deficitNorm =
      double(myDeficit) / std::max(1.0, maxDeficit);

  const double rateNorm =
      double(myRate) / std::max(1.0, maxRate);

  const double prioNorm =
      double(myPrio) / std::max(1.0, maxPrio);

  const double hopNorm =
      double(myHop) / std::max(1.0, maxHop);

  const double nowSec = Simulator::Now().GetSeconds();

  double lastHelpSec = -1.0;

  auto itAssist = m_lastRelayAssistSec.find(relayDstKmNodeId);
  if (itAssist != m_lastRelayAssistSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itAssist->second);
  }

  auto itBorrow = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (itBorrow != m_lastRelayBorrowSec.end())
  {
    lastHelpSec = std::max(lastHelpSec, itBorrow->second);
  }

  double ageSec = nowSec;
  if (lastHelpSec >= 0.0)
  {
    ageSec = nowSec - lastHelpSec;
    if (ageSec < 0.0)
    {
      ageSec = 0.0;
    }
  }

  const double starvationNorm =
      (m_sourceNeedStarvationWindowSec > 0.0)
          ? A20Clamp01(ageSec / m_sourceNeedStarvationWindowSec)
          : 0.0;

  double recentPenaltyNorm = 0.0;
  if (lastHelpSec >= 0.0 && m_sourceNeedRecentHelpWindowSec > 0.0)
  {
    recentPenaltyNorm =
        A20Clamp01(1.0 - (ageSec / m_sourceNeedRecentHelpWindowSec));
  }

    const double deficitTerm =
      m_sourceNeedDeficitWeight * deficitNorm;

  const double rateTerm =
      m_sourceNeedRateWeight * rateNorm;

  const double hopTerm =
      m_sourceNeedHopWeight * hopNorm;

  const double priorityTerm =
      m_sourceNeedPriorityWeight * prioNorm;

  const double starvationTerm =
      m_sourceNeedStarvationWeight * starvationNorm;

  const double recentHelpPenaltyTerm =
      m_sourceNeedRecentHelpPenaltyWeight * recentPenaltyNorm;

  const double rawNeed =
      deficitTerm +
      rateTerm +
      hopTerm +
      priorityTerm +
      starvationTerm -
      recentHelpPenaltyTerm;

  const double needScore = std::max(0.0, rawNeed);

  const double pathFactor =
      GetSourcePathFeasibilityFactor(relayDstKmNodeId);

  const double finalScore = needScore * pathFactor;

  if (m_enableSourceWinnerDebugLog)
  {
    NS_LOG_UNCOND("[A20-NEED-SCORE] t=" << Simulator::Now().GetSeconds()
              << " kms=" << GetNode()->GetId()
                  << " relayDst=" << relayDstKmNodeId
                                   << " deficitBits=" << myDeficit
                  << " deficitNorm=" << deficitNorm
                  << " deficitTerm=" << deficitTerm
                  << " rateBps=" << myRate
                  << " rateNorm=" << rateNorm
                  << " rateTerm=" << rateTerm
                  << " hopCount=" << myHop
                  << " hopNorm=" << hopNorm
                  << " hopTerm=" << hopTerm
                  << " priority=" << myPrio
                  << " priorityNorm=" << prioNorm
                  << " priorityTerm=" << priorityTerm
                  << " starvationAgeSec=" << ageSec
                  << " starvationNorm=" << starvationNorm
                  << " starvationTerm=" << starvationTerm
                  << " recentHelpPenalty=" << recentPenaltyNorm
                  << " recentHelpPenaltyTerm=" << recentHelpPenaltyTerm
                  << " wD=" << m_sourceNeedDeficitWeight
                  << " wR=" << m_sourceNeedRateWeight
                  << " wH=" << m_sourceNeedHopWeight
                  << " wP=" << m_sourceNeedPriorityWeight
                  << " wS=" << m_sourceNeedStarvationWeight
                  << " wC=" << m_sourceNeedRecentHelpPenaltyWeight
                  << " needScore=" << needScore
                  << " pathFactor=" << pathFactor
                  << " finalScore=" << finalScore);
  }

  return finalScore;
}

/*
uint32_t
QKDKeyManagerSystemApplication::SelectSourceRecommendedRelayWinner()
{
  uint32_t bestDst = 0;
  double bestScore = -1.0;

  for (const auto& kv : m_relayOfferedRateBps)
  {
    const uint32_t candDst = kv.first;
    const double candScore = GetSourceGlobalWinnerScore(candDst);

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-CAND] kms=" << GetNode()->GetId()
                    << " relayDst=" << candDst
                    << " globalScore=" << candScore);
    }

    if (candScore > bestScore ||
        (candScore == bestScore && (bestDst == 0 || candDst < bestDst)))
    {
      bestScore = candScore;
      bestDst = candDst;
    }
  }

  if (m_enableSourceWinnerDebugLog)
  {
    NS_LOG_UNCOND("[SRC-WINNER-SELECT] kms=" << GetNode()->GetId()
                  << " bestDst=" << bestDst
                  << " bestScore=" << bestScore);
  }

  return bestDst;
}
*/

uint32_t
QKDKeyManagerSystemApplication::SelectSourceRecommendedRelayWinner()
{
  uint32_t bestDst = 0;
  double bestScore = -1.0;

  for (const auto& kv : m_relayOfferedRateBps)
  {
    const uint32_t candDst = kv.first;
    const double candScore = GetSourceGlobalWinnerScore(candDst);

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-CAND] kms=" << GetNode()->GetId()
                    << " relayDst=" << candDst
                    << " globalScore=" << candScore);
    }

    if (candScore <= 0.0)
    {
      continue;
    }

    if (candScore > bestScore ||
        (candScore == bestScore && (bestDst == 0 || candDst < bestDst)))
    {
      bestScore = candScore;
      bestDst = candDst;
    }
  }

  if (m_enableSourceWinnerDebugLog)
  {
    NS_LOG_UNCOND("[A20-NEED-WINNER] t=" << Simulator::Now().GetSeconds()
              << " kms=" << GetNode()->GetId()
                  << " bestDst=" << bestDst
                  << " bestScore=" << bestScore
                  << " reason=max_final_score");

    NS_LOG_UNCOND("[SRC-WINNER-SELECT] kms=" << GetNode()->GetId()
                  << " bestDst=" << bestDst
                  << " bestScore=" << bestScore);
  }

  return bestDst;
}


void
QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation()
{
  if (!(m_enableSourceWinnerRecommendation && m_enableSourceWinnerCoordinator))
  {
    return;
  }

  // cleanup stale path txns before choosing next winner
  const double nowSecCleanup = Simulator::Now().GetSeconds();
  for (auto& kv : m_relayPathTxnByDst)
  {
    if (kv.second.active && nowSecCleanup > kv.second.validUntilSec)
    {
      kv.second.active = false;

      NS_LOG_UNCOND("[A20-PATH-TXN-STALE-CLEAR] kms=" << GetNode()->GetId()
                    << " relayDst=" << kv.first
                    << " reason=expired_before_new_source_round");
    }
  }

  // V1/MVP:
  // while one path borrow transaction is active, do NOT start a new source round
  if (HasAnyActiveRelayPathTxn())
  {
    const uint32_t activeDst = GetAnyActiveRelayPathTxnDst();

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-SKIP] kms=" << GetNode()->GetId()
                    << " activeRelayDst=" << activeDst
                    << " reason=path_txn_already_active");
    }

    m_sourceWinnerEvent =
        Simulator::Schedule(Seconds(m_sourceWinnerPeriodSec),
                            &QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation,
                            this);
    return;
  }

  if (m_enableSourcePathFeasibilityProbe)
  {
    StartSourcePathProbeRound();

    m_sourceWinnerEvent =
        Simulator::Schedule(Seconds(m_sourceWinnerPeriodSec),
                            &QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation,
                            this);
    return;
  }

  const uint32_t winnerDst = SelectSourceRecommendedRelayWinner();
  const double nowSec = Simulator::Now().GetSeconds();
  const double validUntilSec = nowSec + m_sourceWinnerValiditySec;

  ++m_sourceWinnerEpochCounter;

  if (winnerDst != 0)
  {
    m_activeSourceWinnerHint.valid = true;
    m_activeSourceWinnerHint.winnerDstKmNodeId = winnerDst;
    m_activeSourceWinnerHint.epochId = m_sourceWinnerEpochCounter;
    m_activeSourceWinnerHint.validUntilSec = validUntilSec;
    m_activeSourceWinnerHint.strictMode = m_sourceWinnerStrictMode;

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-ARM] kms=" << GetNode()->GetId()
                    << " winnerDst=" << winnerDst
                    << " epochId=" << m_sourceWinnerEpochCounter
                    << " validUntilSec=" << validUntilSec
                    << " strictMode=" << (m_sourceWinnerStrictMode ? 1 : 0));
    }

    Ptr<QBuffer> qBuffer = GetQBuffer(GetController()->GetRoute(winnerDst).GetNextHop());
    NS_ASSERT(qBuffer);

    uint32_t seedPulseBits =
        (m_relayBorrowBatchCapBits > 0)
            ? m_relayBorrowBatchCapBits
            : qBuffer->GetKeySize();

    seedPulseBits -= (seedPulseBits % qBuffer->GetKeySize());
    if (seedPulseBits == 0)
    {
      seedPulseBits = qBuffer->GetKeySize();
    }

    m_activeSourceWinnerHint.seedPulseBits = seedPulseBits;

    SendSourceWinnerRecommendation(winnerDst,
                                   m_sourceWinnerEpochCounter,
                                   validUntilSec,
                                   m_sourceWinnerStrictMode,
                                   seedPulseBits);
  }

  m_sourceWinnerEvent =
      Simulator::Schedule(Seconds(m_sourceWinnerPeriodSec),
                          &QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation,
                          this);
}

/*void
QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation()
{
  if (!(m_enableSourceWinnerRecommendation && m_enableSourceWinnerCoordinator))
  {
    return;
  }

    // cleanup stale path txns before choosing next winner
  const double nowSecCleanup = Simulator::Now().GetSeconds();
  for (auto& kv : m_relayPathTxnByDst)
  {
    if (kv.second.active && nowSecCleanup > kv.second.validUntilSec)
    {
      kv.second.active = false;

      NS_LOG_UNCOND("[A20-PATH-TXN-STALE-CLEAR] kms=" << GetNode()->GetId()
                    << " relayDst=" << kv.first
                    << " reason=expired_before_new_source_round");
    }
  }

  const uint32_t winnerDst = SelectSourceRecommendedRelayWinner();
  const double nowSec = Simulator::Now().GetSeconds();
  const double validUntilSec = nowSec + m_sourceWinnerValiditySec;

  ++m_sourceWinnerEpochCounter;

  if (winnerDst != 0)
  {
    m_activeSourceWinnerHint.valid = true;
    m_activeSourceWinnerHint.winnerDstKmNodeId = winnerDst;
    m_activeSourceWinnerHint.epochId = m_sourceWinnerEpochCounter;
    m_activeSourceWinnerHint.validUntilSec = validUntilSec;
    m_activeSourceWinnerHint.strictMode = m_sourceWinnerStrictMode;

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-ARM] kms=" << GetNode()->GetId()
                    << " winnerDst=" << winnerDst
                    << " epochId=" << m_sourceWinnerEpochCounter
                    << " validUntilSec=" << validUntilSec
                    << " strictMode=" << (m_sourceWinnerStrictMode ? 1 : 0));
    }

        Ptr<QBuffer> qBuffer = GetQBuffer(GetController()->GetRoute(winnerDst).GetNextHop());
    NS_ASSERT(qBuffer);

    uint32_t seedPulseBits =
        (m_relayBorrowBatchCapBits > 0)
            ? m_relayBorrowBatchCapBits
            : qBuffer->GetKeySize();

    seedPulseBits -= (seedPulseBits % qBuffer->GetKeySize());
    if (seedPulseBits == 0)
    {
      seedPulseBits = qBuffer->GetKeySize();
    }

    m_activeSourceWinnerHint.seedPulseBits = seedPulseBits;

    SendSourceWinnerRecommendation(winnerDst,
                                   m_sourceWinnerEpochCounter,
                                   validUntilSec,
                                   m_sourceWinnerStrictMode,
                                   seedPulseBits);
  }

  m_sourceWinnerEvent =
      Simulator::Schedule(Seconds(m_sourceWinnerPeriodSec),
                          &QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation,
                          this);
}*/

uint64_t
QKDKeyManagerSystemApplication::AllocateSourcePathProbeId()
{
  ++m_sourcePathProbeCounter;

  const uint64_t nodePart =
      static_cast<uint64_t>(GetNode()->GetId()) << 32;

  return nodePart | m_sourcePathProbeCounter;
}

uint32_t
QKDKeyManagerSystemApplication::GetSourceProbeRequestedBits(uint32_t relayDstKmNodeId)
{
  if (relayDstKmNodeId == 0)
  {
    return 0;
  }

  QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDstKmNodeId);
  const uint32_t nextHop = conn.GetNextHop();
  if (nextHop == 0 || nextHop == GetNode()->GetId())
  {
    return 0;
  }

  Ptr<QBuffer> qBuffer = GetQBuffer(nextHop);
  if (!qBuffer)
  {
    return 0;
  }

  const uint32_t keySizeBits = qBuffer->GetKeySize();
  if (keySizeBits == 0)
  {
    return 0;
  }

  uint32_t requestedBits =
      (m_relayBorrowBatchCapBits > 0)
          ? m_relayBorrowBatchCapBits
          : keySizeBits;

  requestedBits -= (requestedBits % keySizeBits);
  if (requestedBits == 0)
  {
    requestedBits = keySizeBits;
  }

  return requestedBits;
}

uint32_t
QKDKeyManagerSystemApplication::ComputeLocalProbeFeasibleBits(uint32_t nextHop,
                                                              uint32_t requestedBits,
                                                              std::string& reason)
{
  reason = "ok";

  if (nextHop == 0 || requestedBits == 0)
  {
    reason = "invalid_probe_request";
    return 0;
  }

  Ptr<QBuffer> qBuffer = GetQBuffer(nextHop);
  if (!qBuffer)
  {
    reason = "missing_qbuffer";
    return 0;
  }

  const uint32_t keySizeBits = qBuffer->GetKeySize();
  if (keySizeBits == 0)
  {
    reason = "invalid_key_size";
    return 0;
  }

  requestedBits -= (requestedBits % keySizeBits);
  if (requestedBits == 0)
  {
    requestedBits = keySizeBits;
  }

  if (m_relayBorrowBatchCapBits > 0 && requestedBits > m_relayBorrowBatchCapBits)
  {
    requestedBits = m_relayBorrowBatchCapBits;
    requestedBits -= (requestedBits % keySizeBits);
    if (requestedBits == 0)
    {
      requestedBits = keySizeBits;
    }
  }

  auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
  if (ap != m_relayOwnerAssistPendingByNextHop.end() && ap->second.armed)
  {
    reason = "owner_assist_already_pending";
    return 0;
  }

  if (!PassRelayFeederCooldown(nextHop))
  {
    reason = "feeder_cooldown_active";
    return 0;
  }

  uint32_t availableBits = qBuffer->GetServeableBits(QBuffer::ServeReason::RELAY_FEED);
  availableBits -= (availableBits % keySizeBits);

  const uint32_t feasibleBits = std::min(requestedBits, availableBits);
  if (feasibleBits == 0)
  {
    reason = "no_relay_feed_headroom";
  }

  return feasibleBits;
}

std::vector<uint32_t>
QKDKeyManagerSystemApplication::SelectSourceProbeCandidates() const
{
  std::vector<std::pair<double, uint32_t>> scored;

  for (const auto& kv : m_relayOfferedRateBps)
  {
    const uint32_t candDst = kv.first;
    const double candScore = GetSourceGlobalWinnerScore(candDst);

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[A20-PROBE-CAND] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " relayDst=" << candDst
                    << " needScore=" << candScore);
    }

    if (candDst == 0 || candScore <= 0.0)
    {
      continue;
    }

    scored.push_back(std::make_pair(candScore, candDst));
  }

  std::sort(scored.begin(), scored.end(),
            [](const std::pair<double, uint32_t>& a,
               const std::pair<double, uint32_t>& b) -> bool
            {
              if (a.first != b.first)
              {
                return a.first > b.first;
              }
              return a.second < b.second;
            });

  std::vector<uint32_t> candidates;
  const uint32_t topK = std::max<uint32_t>(1u, m_sourceProbeTopK);

  for (const auto& item : scored)
  {
    if (candidates.size() >= topK)
    {
      break;
    }
    candidates.push_back(item.second);
  }

  return candidates;
}

void
QKDKeyManagerSystemApplication::SendRelayPathProbeRequest(uint32_t nextHop,
                                                          uint32_t relayDstKmNodeId,
                                                          uint32_t requestedBits,
                                                          uint64_t probeId,
                                                          uint32_t originKmNodeId,
                                                          uint32_t feasibleBitsSoFar,
                                                          uint32_t checkedHopCount)
{
  if (!m_enableSourcePathFeasibilityProbe ||
      nextHop == 0 ||
      relayDstKmNodeId == 0 ||
      requestedBits == 0 ||
      probeId == 0)
  {
    return;
  }

  Ipv4Address peerAddress = GetPeerKmAddress(nextHop);

  nlohmann::json payload;
  payload["sender_kms_node_id"] = GetNode()->GetId();
  payload["origin_kms_node_id"] = (originKmNodeId != 0) ? originKmNodeId : GetNode()->GetId();
  payload["relay_dst_km_node_id"] = relayDstKmNodeId;
  payload["requested_bits"] = requestedBits;
  payload["probe_id"] = probeId;
  payload["feasible_bits_so_far"] = feasibleBitsSoFar;
  payload["checked_hop_count"] = checkedHopCount;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_path_probe";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>((uint8_t*)(hMessage).c_str(), hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = RELAY_PATH_PROBE;
  query.peerNodeId = nextHop;
  query.relay_flow_id = relayDstKmNodeId;
  query.requested_bits = requestedBits;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  NS_LOG_UNCOND("[A20-PROBE-REQ-SEND] t=" << Simulator::Now().GetSeconds()
                << " kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDst=" << relayDstKmNodeId
                << " requestedBits=" << requestedBits
                << " feasibleBitsSoFar=" << feasibleBitsSoFar
                << " checkedHopCount=" << checkedHopCount
                << " probeId=" << probeId
                << " origin=" << ((originKmNodeId != 0) ? originKmNodeId : GetNode()->GetId()));
}

void
QKDKeyManagerSystemApplication::SendRelayPathProbeAck(uint32_t upstreamHop,
                                                      uint32_t relayDstKmNodeId,
                                                      uint64_t probeId,
                                                      uint32_t originKmNodeId,
                                                      bool safe,
                                                      uint32_t feasibleBits,
                                                      uint32_t checkedHopCount,
                                                      const std::string& reason)
{
  if (!m_enableSourcePathFeasibilityProbe ||
      upstreamHop == 0 ||
      relayDstKmNodeId == 0 ||
      probeId == 0)
  {
    return;
  }

  Ipv4Address peerAddress = GetPeerKmAddress(upstreamHop);

  nlohmann::json payload;
  payload["sender_kms_node_id"] = GetNode()->GetId();
  payload["origin_kms_node_id"] = originKmNodeId;
  payload["relay_dst_km_node_id"] = relayDstKmNodeId;
  payload["probe_id"] = probeId;
  payload["safe"] = safe ? 1u : 0u;
  payload["feasible_bits"] = feasibleBits;
  payload["checked_hop_count"] = checkedHopCount;
  payload["reason"] = reason;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_path_probe_ack";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>((uint8_t*)(hMessage).c_str(), hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = RELAY_PATH_PROBE_ACK;
  query.peerNodeId = upstreamHop;
  query.relay_flow_id = relayDstKmNodeId;
  query.requested_bits = feasibleBits;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  NS_LOG_UNCOND("[A20-PROBE-ACK-SEND] t=" << Simulator::Now().GetSeconds()
                << " kms=" << GetNode()->GetId()
                << " upstreamHop=" << upstreamHop
                << " relayDst=" << relayDstKmNodeId
                << " feasibleBits=" << feasibleBits
                << " checkedHopCount=" << checkedHopCount
                << " probeId=" << probeId
                << " origin=" << originKmNodeId
                << " safe=" << (safe ? 1 : 0)
                << " reason=" << reason);
}

void
QKDKeyManagerSystemApplication::ProcessRelayPathProbeRequest(HTTPMessage headerIn,
                                                             Ptr<Socket> socket)
{
  nlohmann::json payload;
  try
  {
    payload = nlohmann::json::parse(headerIn.GetMessageBodyString());
  }
  catch(...)
  {
    NS_FATAL_ERROR(this << "JSON parse error in ProcessRelayPathProbeRequest!");
  }

  const uint32_t senderKmNodeId = payload.value("sender_kms_node_id", 0u);
  const uint32_t originKmNodeId = payload.value("origin_kms_node_id", 0u);
  const uint32_t relayDstKmNodeId = payload.value("relay_dst_km_node_id", 0u);
  uint32_t requestedBits = payload.value("requested_bits", 0u);
  const uint64_t probeId = payload.value("probe_id", 0ull);
  uint32_t feasibleBitsSoFar = payload.value("feasible_bits_so_far", requestedBits);
  uint32_t checkedHopCount = payload.value("checked_hop_count", 0u);

  HTTPMessage::HttpStatus statusCode = HTTPMessage::HttpStatus::Ok;
  nlohmann::json jresp;
  jresp["accepted"] = 0;
  jresp["relay_dst_km_node_id"] = relayDstKmNodeId;
  jresp["probe_id"] = probeId;

  if (!m_enableSourcePathFeasibilityProbe ||
      senderKmNodeId == 0 ||
      originKmNodeId == 0 ||
      relayDstKmNodeId == 0 ||
      requestedBits == 0 ||
      probeId == 0)
  {
    statusCode = HTTPMessage::HttpStatus::BadRequest;
  }
  else if (GetNode()->GetId() == relayDstKmNodeId)
  {
    SendRelayPathProbeAck(senderKmNodeId,
                          relayDstKmNodeId,
                          probeId,
                          originKmNodeId,
                          feasibleBitsSoFar > 0,
                          feasibleBitsSoFar,
                          checkedHopCount,
                          "endpoint_reached");

    jresp["accepted"] = 1;

    NS_LOG_UNCOND("[A20-PROBE-ENDPOINT] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " sender=" << senderKmNodeId
                  << " relayDst=" << relayDstKmNodeId
                  << " feasibleBits=" << feasibleBitsSoFar
                  << " checkedHopCount=" << checkedHopCount
                  << " probeId=" << probeId);
  }
  else
  {
    QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDstKmNodeId);
    const uint32_t nextHop = conn.GetNextHop();

    if (nextHop == 0 || nextHop == GetNode()->GetId())
    {
      statusCode = HTTPMessage::HttpStatus::Conflict;

      SendRelayPathProbeAck(senderKmNodeId,
                            relayDstKmNodeId,
                            probeId,
                            originKmNodeId,
                            false,
                            0,
                            checkedHopCount,
                            "no_valid_next_hop");
    }
    else if (GetNode()->GetId() > nextHop)
    {
      statusCode = HTTPMessage::HttpStatus::Conflict;

      SendRelayPathProbeAck(senderKmNodeId,
                            relayDstKmNodeId,
                            probeId,
                            originKmNodeId,
                            false,
                            0,
                            checkedHopCount,
                            "primary_owner_direct_stage_not_supported");
    }
    else
    {
      std::string localReason;
      const uint32_t localFeasibleBits =
          ComputeLocalProbeFeasibleBits(nextHop, requestedBits, localReason);

      uint32_t aggregateFeasibleBits =
          std::min(feasibleBitsSoFar, localFeasibleBits);

      checkedHopCount += 1;

      if (aggregateFeasibleBits == 0)
      {
        SendRelayPathProbeAck(senderKmNodeId,
                              relayDstKmNodeId,
                              probeId,
                              originKmNodeId,
                              false,
                              0,
                              checkedHopCount,
                              localReason);

        jresp["accepted"] = 1;

        NS_LOG_UNCOND("[A20-PROBE-LOCAL-UNSAFE] t=" << Simulator::Now().GetSeconds()
                      << " kms=" << GetNode()->GetId()
                      << " sender=" << senderKmNodeId
                      << " relayDst=" << relayDstKmNodeId
                      << " nextHop=" << nextHop
                      << " requestedBits=" << requestedBits
                      << " localFeasibleBits=" << localFeasibleBits
                      << " probeId=" << probeId
                      << " reason=" << localReason);
      }
      else
      {
        SourcePathProbeState& st = m_sourcePathProbeById[probeId];
        st.active = true;
        st.completed = false;
        st.probeId = probeId;
        st.roundId = 0;
        st.relayDstKmNodeId = relayDstKmNodeId;
        st.originKmNodeId = originKmNodeId;
        st.upstreamKmNodeId = senderKmNodeId;
        st.downstreamKmNodeId = nextHop;
        st.requestedBits = requestedBits;
        st.feasibleBits = aggregateFeasibleBits;
        st.checkedHopCount = checkedHopCount;
        st.createdSec = Simulator::Now().GetSeconds();
        st.validUntilSec = st.createdSec + m_sourceProbeTtlSec;
        st.reason = "forwarded";

        SendRelayPathProbeRequest(nextHop,
                                  relayDstKmNodeId,
                                  requestedBits,
                                  probeId,
                                  originKmNodeId,
                                  aggregateFeasibleBits,
                                  checkedHopCount);

        jresp["accepted"] = 1;
        jresp["next_hop"] = nextHop;

        NS_LOG_UNCOND("[A20-PROBE-FWD] t=" << Simulator::Now().GetSeconds()
                      << " kms=" << GetNode()->GetId()
                      << " sender=" << senderKmNodeId
                      << " nextHop=" << nextHop
                      << " relayDst=" << relayDstKmNodeId
                      << " requestedBits=" << requestedBits
                      << " aggregateFeasibleBits=" << aggregateFeasibleBits
                      << " checkedHopCount=" << checkedHopCount
                      << " probeId=" << probeId);
      }
    }
  }

  HTTPMessage httpMessage;
  httpMessage.CreateResponse(statusCode, jresp.dump(), {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri()}
  });

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>((uint8_t*)(hMessage).c_str(), hMessage.size());
  NS_ASSERT(packet);

  SendToSocketPairKMS(socket, packet);
}

void
QKDKeyManagerSystemApplication::ProcessRelayPathProbeAckRequest(HTTPMessage headerIn,
                                                                Ptr<Socket> socket)
{
  nlohmann::json payload;
  try
  {
    payload = nlohmann::json::parse(headerIn.GetMessageBodyString());
  }
  catch(...)
  {
    NS_FATAL_ERROR(this << "JSON parse error in ProcessRelayPathProbeAckRequest!");
  }

  const uint32_t senderKmNodeId = payload.value("sender_kms_node_id", 0u);
  const uint32_t originKmNodeId = payload.value("origin_kms_node_id", 0u);
  const uint32_t relayDstKmNodeId = payload.value("relay_dst_km_node_id", 0u);
  const uint64_t probeId = payload.value("probe_id", 0ull);
  const bool safe = payload.value("safe", 0u) != 0u;
  const uint32_t feasibleBits = payload.value("feasible_bits", 0u);
  const uint32_t checkedHopCount = payload.value("checked_hop_count", 0u);
  const std::string reason = payload.value("reason", std::string("none"));

  const bool isSource =
      (originKmNodeId != 0 && GetNode()->GetId() == originKmNodeId);

  auto it = m_sourcePathProbeById.find(probeId);

  NS_LOG_UNCOND("[A20-PROBE-ACK-RECV] t=" << Simulator::Now().GetSeconds()
                << " kms=" << GetNode()->GetId()
                << " sender=" << senderKmNodeId
                << " origin=" << originKmNodeId
                << " relayDst=" << relayDstKmNodeId
                << " feasibleBits=" << feasibleBits
                << " checkedHopCount=" << checkedHopCount
                << " probeId=" << probeId
                << " isSource=" << (isSource ? 1 : 0)
                << " safe=" << (safe ? 1 : 0)
                << " reason=" << reason);

  if (isSource)
  {
    if (it != m_sourcePathProbeById.end())
    {
      SourcePathProbeState& st = it->second;
      st.completed = true;
      st.active = false;
      st.safe = safe;
      st.feasibleBits = feasibleBits;
      st.checkedHopCount = checkedHopCount;
      st.reason = reason;
    }
  }
  else
  {
    uint32_t upstreamHop = 0;
    if (it != m_sourcePathProbeById.end())
    {
      upstreamHop = it->second.upstreamKmNodeId;
    }

    if (upstreamHop != 0)
    {
      SendRelayPathProbeAck(upstreamHop,
                            relayDstKmNodeId,
                            probeId,
                            originKmNodeId,
                            safe,
                            feasibleBits,
                            checkedHopCount,
                            reason);

      if (it != m_sourcePathProbeById.end())
      {
        it->second.completed = true;
        it->second.active = false;
        it->second.safe = safe;
        it->second.feasibleBits = feasibleBits;
        it->second.checkedHopCount = checkedHopCount;
        it->second.reason = "ack_forwarded_upstream";
      }
    }
    else
    {
      NS_LOG_UNCOND("[A20-PROBE-ACK-DROP] kms=" << GetNode()->GetId()
                    << " relayDst=" << relayDstKmNodeId
                    << " probeId=" << probeId
                    << " reason=no_upstream_hop");
    }
  }

  HTTPMessage httpMessage;
  httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "");

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>((uint8_t*)(hMessage).c_str(), hMessage.size());
  NS_ASSERT(packet);

  SendToSocketPairKMS(socket, packet);
}

void
QKDKeyManagerSystemApplication::StartSourcePathProbeRound()
{
  if (!(m_enableSourceWinnerRecommendation &&
        m_enableSourceWinnerCoordinator &&
        m_enableSourcePathFeasibilityProbe))
  {
    return;
  }

  ++m_sourcePathProbeRoundCounter;
  const uint64_t roundId = m_sourcePathProbeRoundCounter;
  const double nowSec = Simulator::Now().GetSeconds();

  const std::vector<uint32_t> candidates = SelectSourceProbeCandidates();

  if (m_enableSourceWinnerDebugLog)
  {
    NS_LOG_UNCOND("[A20-PROBE-ROUND-BEGIN] t=" << nowSec
                  << " kms=" << GetNode()->GetId()
                  << " roundId=" << roundId
                  << " candidateCount=" << candidates.size()
                  << " topK=" << m_sourceProbeTopK);
  }

  for (const uint32_t candDst : candidates)
  {
    QKDLocationRegisterEntry conn = GetController()->GetRoute(candDst);
    const uint32_t nextHop = conn.GetNextHop();
    const uint32_t requestedBits = GetSourceProbeRequestedBits(candDst);
    const uint64_t probeId = AllocateSourcePathProbeId();
    const double needScore = GetSourceGlobalWinnerScore(candDst);

    SourcePathProbeState& st = m_sourcePathProbeById[probeId];
    st.active = true;
    st.completed = false;
    st.probeId = probeId;
    st.roundId = roundId;
    st.relayDstKmNodeId = candDst;
    st.originKmNodeId = GetNode()->GetId();
    st.upstreamKmNodeId = 0;
    st.downstreamKmNodeId = nextHop;
    st.requestedBits = requestedBits;
    st.needScore = needScore;
    st.createdSec = nowSec;
    st.validUntilSec = nowSec + m_sourceProbeTtlSec;

    std::string localReason;
    const uint32_t localFeasibleBits =
        ComputeLocalProbeFeasibleBits(nextHop, requestedBits, localReason);

    if (nextHop == 0 || nextHop == GetNode()->GetId() || requestedBits == 0)
    {
      st.completed = true;
      st.active = false;
      st.safe = false;
      st.feasibleBits = 0;
      st.reason = "invalid_first_hop";
    }
    else if (localFeasibleBits == 0)
    {
      st.completed = true;
      st.active = false;
      st.safe = false;
      st.feasibleBits = 0;
      st.checkedHopCount = 1;
      st.reason = localReason;
    }
    else
    {
      st.feasibleBits = localFeasibleBits;
      st.checkedHopCount = 1;
      st.reason = "probe_sent";

      SendRelayPathProbeRequest(nextHop,
                                candDst,
                                requestedBits,
                                probeId,
                                GetNode()->GetId(),
                                localFeasibleBits,
                                1);
    }

    NS_LOG_UNCOND("[A20-PROBE-SOURCE-CAND] t=" << nowSec
                  << " kms=" << GetNode()->GetId()
                  << " roundId=" << roundId
                  << " relayDst=" << candDst
                  << " nextHop=" << nextHop
                  << " requestedBits=" << requestedBits
                  << " localFeasibleBits=" << localFeasibleBits
                  << " needScore=" << needScore
                  << " probeId=" << probeId
                  << " completed=" << (st.completed ? 1 : 0)
                  << " reason=" << st.reason);
  }

  if (m_sourcePathProbeFinalizeEvent.IsPending())
  {
    Simulator::Cancel(m_sourcePathProbeFinalizeEvent);
  }

  m_sourcePathProbeFinalizeEvent =
      Simulator::Schedule(Seconds(m_sourceProbeWaitSec),
                          &QKDKeyManagerSystemApplication::FinalizeSourcePathProbeRound,
                          this,
                          roundId);
}

void
QKDKeyManagerSystemApplication::FinalizeSourcePathProbeRound(uint64_t roundId)
{
  if (!(m_enableSourceWinnerRecommendation &&
        m_enableSourceWinnerCoordinator &&
        m_enableSourcePathFeasibilityProbe))
  {
    return;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  uint32_t bestDst = 0;
  uint32_t bestSeedPulseBits = 0;
  double bestScore = -1.0;
  std::string bestReason = "none";

  for (const auto& kv : m_sourcePathProbeById)
  {
    const SourcePathProbeState& st = kv.second;

    if (st.roundId != roundId || st.relayDstKmNodeId == 0)
    {
      continue;
    }

    const bool expired =
        (m_sourceProbeTtlSec > 0.0 && nowSec > st.validUntilSec);

    const double feasibleFrac =
        (st.requestedBits > 0)
            ? (static_cast<double>(st.feasibleBits) /
               static_cast<double>(st.requestedBits))
            : 0.0;

    const bool accepted =
        st.completed &&
        !expired &&
        st.safe &&
        feasibleFrac >= A20Clamp01(m_sourceProbeRequiredFeasibilityFrac);

    const double finalScore =
        accepted ? (st.needScore * std::max(0.0, feasibleFrac)) : 0.0;

    NS_LOG_UNCOND("[A20-PROBE-RESULT] t=" << nowSec
                  << " kms=" << GetNode()->GetId()
                  << " roundId=" << roundId
                  << " relayDst=" << st.relayDstKmNodeId
                  << " completed=" << (st.completed ? 1 : 0)
                  << " safe=" << (st.safe ? 1 : 0)
                  << " expired=" << (expired ? 1 : 0)
                  << " requestedBits=" << st.requestedBits
                  << " feasibleBits=" << st.feasibleBits
                  << " feasibleFrac=" << feasibleFrac
                  << " requiredFrac=" << m_sourceProbeRequiredFeasibilityFrac
                  << " checkedHopCount=" << st.checkedHopCount
                  << " needScore=" << st.needScore
                  << " finalScore=" << finalScore
                  << " accepted=" << (accepted ? 1 : 0)
                  << " reason=" << st.reason);

    if (!accepted)
    {
      continue;
    }

    if (finalScore > bestScore ||
        (finalScore == bestScore && (bestDst == 0 || st.relayDstKmNodeId < bestDst)))
    {
      bestScore = finalScore;
      bestDst = st.relayDstKmNodeId;
      bestSeedPulseBits = st.requestedBits;
      bestReason = st.reason;
    }
  }

  ++m_sourceWinnerEpochCounter;

  if (bestDst == 0)
  {
    m_activeSourceWinnerHint.valid = false;

    NS_LOG_UNCOND("[A20-PROBE-WINNER-NONE] t=" << nowSec
                  << " kms=" << GetNode()->GetId()
                  << " roundId=" << roundId
                  << " epochId=" << m_sourceWinnerEpochCounter
                  << " reason=no_safe_candidate");
    return;
  }

  const double validUntilSec = nowSec + m_sourceWinnerValiditySec;

  m_activeSourceWinnerHint.valid = true;
  m_activeSourceWinnerHint.winnerDstKmNodeId = bestDst;
  m_activeSourceWinnerHint.epochId = m_sourceWinnerEpochCounter;
  m_activeSourceWinnerHint.validUntilSec = validUntilSec;
  m_activeSourceWinnerHint.strictMode = m_sourceWinnerStrictMode;
  m_activeSourceWinnerHint.seedPulseBits = bestSeedPulseBits;

  NS_LOG_UNCOND("[A20-PROBE-WINNER] t=" << nowSec
                << " kms=" << GetNode()->GetId()
                << " roundId=" << roundId
                << " winnerDst=" << bestDst
                << " epochId=" << m_sourceWinnerEpochCounter
                << " seedPulseBits=" << bestSeedPulseBits
                << " finalScore=" << bestScore
                << " validUntilSec=" << validUntilSec
                << " strictMode=" << (m_sourceWinnerStrictMode ? 1 : 0)
                << " reason=" << bestReason);

  SendSourceWinnerRecommendation(bestDst,
                                 m_sourceWinnerEpochCounter,
                                 validUntilSec,
                                 m_sourceWinnerStrictMode,
                                 bestSeedPulseBits);
}


uint64_t
QKDKeyManagerSystemApplication::AllocateRelayPathTxnId()
{
  ++m_relayPathTxnCounter;

  const uint64_t nodePart =
      static_cast<uint64_t>(GetNode()->GetId()) << 32;

  return nodePart | m_relayPathTxnCounter;
}

void
QKDKeyManagerSystemApplication::SendRelayPathBorrowRequest(uint32_t nextHop,
                                                           uint32_t relayDstKmNodeId,
                                                           uint32_t requestedBits,
                                                           uint64_t txId,
                                                           uint32_t originKmNodeId)
{
  if (!m_enableRelayPathTargetPropagation ||
      nextHop == 0 ||
      relayDstKmNodeId == 0 ||
      requestedBits == 0 ||
      txId == 0)
  {
    return;
  }

  Ipv4Address peerAddress = GetPeerKmAddress(nextHop);

  nlohmann::json payload;
  payload["sender_kms_node_id"] = GetNode()->GetId();
  payload["origin_kms_node_id"] = (originKmNodeId != 0) ? originKmNodeId : GetNode()->GetId();
  payload["relay_dst_km_node_id"] = relayDstKmNodeId;
  payload["requested_bits"] = requestedBits;
  payload["tx_id"] = txId;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_path_borrow";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = RELAY_PATH_BORROW;
  query.peerNodeId = nextHop;
  query.relay_flow_id = relayDstKmNodeId;
  query.requested_bits = requestedBits;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-SEND] kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDst=" << relayDstKmNodeId
                << " requestedBits=" << requestedBits
                << " txId=" << txId
                << " origin=" << ((originKmNodeId != 0) ? originKmNodeId : GetNode()->GetId()));
}

void
QKDKeyManagerSystemApplication::ProcessRelayPathBorrowRequest(HTTPMessage headerIn,
                                                               Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << headerIn.GetUri());

  nlohmann::json payload;
  try
  {
    payload = nlohmann::json::parse(headerIn.GetMessageBodyString());
  }
  catch(...)
  {
    NS_FATAL_ERROR(this << "JSON parse error in ProcessRelayPathBorrowRequest!");
  }

  const uint32_t senderKmNodeId =
      payload.value("sender_kms_node_id", 0u);

  const uint32_t originKmNodeId =
      payload.value("origin_kms_node_id", 0u);

  const uint32_t relayDstKmNodeId =
      payload.value("relay_dst_km_node_id", 0u);

  uint32_t requestedBits =
      payload.value("requested_bits", 0u);

  const uint64_t txId =
      payload.value("tx_id", 0ull);

  HTTPMessage::HttpStatus statusCode = HTTPMessage::HttpStatus::Ok;
  nlohmann::json jresp;
  jresp["accepted"] = 0;
  jresp["relay_dst_km_node_id"] = relayDstKmNodeId;
  jresp["tx_id"] = txId;

  if (!m_enableRelayPathTargetPropagation ||
      senderKmNodeId == 0 ||
      originKmNodeId == 0 ||
      relayDstKmNodeId == 0 ||
      requestedBits == 0 ||
      txId == 0)
  {
    statusCode = HTTPMessage::HttpStatus::BadRequest;
  }
  else if (GetNode()->GetId() == relayDstKmNodeId)
  {
    // Endpoint KMS should not perform another relay stage.
    // If this happens, close the path by ACKing upstream.
    SendRelayPathBorrowAck(senderKmNodeId,
                           relayDstKmNodeId,
                           txId,
                           originKmNodeId,
                           0,
                           true,
                           "endpoint_reached_no_relay_stage");

    jresp["accepted"] = 1;

    NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-ENDPOINT] kms=" << GetNode()->GetId()
                  << " sender=" << senderKmNodeId
                  << " relayDst=" << relayDstKmNodeId
                  << " txId=" << txId
                  << " action=ack_upstream_no_local_relay_stage");
  }
  else
  {
    //////////////////
    QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDstKmNodeId);
    const uint32_t nextHop = conn.GetNextHop();

    if (nextHop == 0 || nextHop == GetNode()->GetId())
    {
      statusCode = HTTPMessage::HttpStatus::Conflict;

      SendRelayPathBorrowAck(senderKmNodeId,
                            relayDstKmNodeId,
                            txId,
                            originKmNodeId,
                            0,
                            false,
                            "no_valid_next_hop");

      NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-FAIL] kms=" << GetNode()->GetId()
                    << " sender=" << senderKmNodeId
                    << " relayDst=" << relayDstKmNodeId
                    << " txId=" << txId
                    << " reason=no_valid_next_hop");
    }
    else
    {
      Ptr<QBuffer> qBuffer = GetQBuffer(nextHop);
      NS_ASSERT(qBuffer);

      const uint32_t keySizeBits = qBuffer->GetKeySize();

      requestedBits -= (requestedBits % keySizeBits);
      if (requestedBits == 0)
      {
        requestedBits = keySizeBits;
      }

            // A20 hard cap:
      // A downstream path-borrow request must never grow above the configured
      // per-stage batch cap.
      if (m_relayBorrowBatchCapBits > 0 &&
          requestedBits > m_relayBorrowBatchCapBits)
      {
        requestedBits = m_relayBorrowBatchCapBits;

        requestedBits -= (requestedBits % keySizeBits);
        if (requestedBits == 0)
        {
          requestedBits = keySizeBits;
        }
      }

      // A20 message-based path stage:
      // Do NOT call SBufferClientCheck(relayDstKmNodeId) here.
      // This KMS may not have a local RELAY_SBUFFER for relayDstKmNodeId.
      // The path request means: perform exactly one stage toward nextHop.
      auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
      if (ap != m_relayOwnerAssistPendingByNextHop.end() &&
          ap->second.armed)
      {
        statusCode = HTTPMessage::HttpStatus::Conflict;

        SendRelayPathBorrowAck(senderKmNodeId,
                              relayDstKmNodeId,
                              txId,
                              originKmNodeId,
                              0,
                              false,
                              "owner_assist_already_pending");

        NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-FAIL] kms=" << GetNode()->GetId()
                      << " sender=" << senderKmNodeId
                      << " origin=" << originKmNodeId
                      << " relayDst=" << relayDstKmNodeId
                      << " nextHop=" << nextHop
                      << " requestedBits=" << requestedBits
                      << " txId=" << txId
                      << " reason=owner_assist_already_pending");
      }
      else if (GetNode()->GetId() > nextHop)
      {
        statusCode = HTTPMessage::HttpStatus::Conflict;

        SendRelayPathBorrowAck(senderKmNodeId,
                              relayDstKmNodeId,
                              txId,
                              originKmNodeId,
                              0,
                              false,
                              "primary_owner_direct_stage_not_supported");

        NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-FAIL] kms=" << GetNode()->GetId()
                      << " sender=" << senderKmNodeId
                      << " origin=" << originKmNodeId
                      << " relayDst=" << relayDstKmNodeId
                      << " nextHop=" << nextHop
                      << " requestedBits=" << requestedBits
                      << " txId=" << txId
                      << " reason=primary_owner_direct_stage_not_supported");
      }
      else
      {
        ArmRelayPathTicket(relayDstKmNodeId,
                          requestedBits,
                          m_relayFeederBorrowCooldownSec);

        StartRelayPathTxn(relayDstKmNodeId,
                          requestedBits,
                          GetNode()->GetId(),
                          m_relayFeederBorrowCooldownSec,
                          txId,
                          originKmNodeId,
                          senderKmNodeId,
                          nextHop);

        auto& pending = m_relayOwnerAssistPendingByNextHop[nextHop];
        pending.armed = true;
        pending.preposition = false;
        pending.relayDstKmNodeId = relayDstKmNodeId;
        pending.requestedBits = requestedBits;
        pending.grantedBits = 0;

        SendRelayAssistRequest(nextHop,
                              relayDstKmNodeId,
                              requestedBits,
                              false);

        jresp["accepted"] = 1;
        jresp["next_hop"] = nextHop;
        jresp["requested_bits"] = requestedBits;

        NS_LOG_UNCOND("[A20-PATH-BORROW-STAGE-ARM] kms=" << GetNode()->GetId()
                      << " sender=" << senderKmNodeId
                      << " origin=" << originKmNodeId
                      << " relayDst=" << relayDstKmNodeId
                      << " nextHop=" << nextHop
                      << " requestedBits=" << requestedBits
                      << " txId=" << txId
                      << " action=owner_assist_request_sent");
      }
    }
  }

  HTTPMessage httpMessage;
  httpMessage.CreateResponse(statusCode, jresp.dump(), {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri()}
  });

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  SendToSocketPairKMS(socket, packet);
}

void
QKDKeyManagerSystemApplication::SendRelayPathBorrowAck(uint32_t upstreamHop,
                                                       uint32_t relayDstKmNodeId,
                                                       uint64_t txId,
                                                       uint32_t originKmNodeId,
                                                       uint32_t committedBits,
                                                       bool success,
                                                       const std::string& reason)
{
  if (!m_enableRelayPathTargetPropagation ||
      upstreamHop == 0 ||
      relayDstKmNodeId == 0 ||
      txId == 0)
  {
    return;
  }

  Ipv4Address peerAddress = GetPeerKmAddress(upstreamHop);

  nlohmann::json payload;
  payload["sender_kms_node_id"] = GetNode()->GetId();
  payload["origin_kms_node_id"] = originKmNodeId;
  payload["relay_dst_km_node_id"] = relayDstKmNodeId;
  payload["tx_id"] = txId;
  payload["committed_bits"] = committedBits;
  payload["success"] = success ? 1u : 0u;
  payload["reason"] = reason;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_path_ack";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = RELAY_PATH_BORROW_ACK;
  query.peerNodeId = upstreamHop;
  query.relay_flow_id = relayDstKmNodeId;
  query.requested_bits = committedBits;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  NS_LOG_UNCOND("[A20-PATH-BORROW-ACK-SEND] kms=" << GetNode()->GetId()
                << " upstreamHop=" << upstreamHop
                << " relayDst=" << relayDstKmNodeId
                << " committedBits=" << committedBits
                << " txId=" << txId
                << " origin=" << originKmNodeId
                << " success=" << (success ? 1 : 0)
                << " reason=" << reason);
}

void
QKDKeyManagerSystemApplication::ProcessRelayPathBorrowAckRequest(HTTPMessage headerIn,
                                                                  Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << headerIn.GetUri());

  nlohmann::json payload;
  try
  {
    payload = nlohmann::json::parse(headerIn.GetMessageBodyString());
  }
  catch(...)
  {
    NS_FATAL_ERROR(this << "JSON parse error in ProcessRelayPathBorrowAckRequest!");
  }

  const uint32_t senderKmNodeId =
      payload.value("sender_kms_node_id", 0u);

  const uint32_t originKmNodeId =
      payload.value("origin_kms_node_id", 0u);

  const uint32_t relayDstKmNodeId =
      payload.value("relay_dst_km_node_id", 0u);

  const uint64_t txId =
      payload.value("tx_id", 0ull);

  const uint32_t committedBits =
      payload.value("committed_bits", 0u);

  const bool success =
      payload.value("success", 0u) != 0u;

  const std::string reason =
      payload.value("reason", std::string("none"));

  auto itTxn = m_relayPathTxnByDst.find(relayDstKmNodeId);

  uint32_t upstreamHop = 0;
  uint64_t localTxId = 0;

  if (itTxn != m_relayPathTxnByDst.end())
  {
    upstreamHop = itTxn->second.upstreamKmNodeId;
    localTxId = itTxn->second.txId;
  }

  const bool isSource =
      (originKmNodeId != 0 && GetNode()->GetId() == originKmNodeId);

  NS_LOG_UNCOND("[A20-PATH-BORROW-ACK-RECV] kms=" << GetNode()->GetId()
                << " sender=" << senderKmNodeId
                << " origin=" << originKmNodeId
                << " relayDst=" << relayDstKmNodeId
                << " committedBits=" << committedBits
                << " txId=" << txId
                << " localTxId=" << localTxId
                << " upstreamHop=" << upstreamHop
                << " isSource=" << (isSource ? 1 : 0)
                << " success=" << (success ? 1 : 0)
                << " reason=" << reason);

  if (isSource)
  {
    if (success)
    {
      // Logical end-to-end path borrow event is counted only at source after ACK.
      m_relayBorrowEventsByDst[relayDstKmNodeId] += 1ull;
    }

    UpdateSourcePathFeedback(relayDstKmNodeId,
                             success,
                             committedBits,
                             txId,
                             reason);

    FinishRelayPathTxn(relayDstKmNodeId,
                       success ? "source_ack_success" : "source_ack_fail");

    NS_LOG_UNCOND("[A20-PATH-BORROW-DONE-SOURCE] kms=" << GetNode()->GetId()
                  << " relayDst=" << relayDstKmNodeId
                  << " committedBits=" << committedBits
                  << " txId=" << txId
                  << " success=" << (success ? 1 : 0));
  }
  else
  {
    if (upstreamHop != 0)
    {
      SendRelayPathBorrowAck(upstreamHop,
                             relayDstKmNodeId,
                             txId,
                             originKmNodeId,
                             committedBits,
                             success,
                             reason);
    }
    else
    {
      NS_LOG_UNCOND("[A20-PATH-BORROW-ACK-DROP] kms=" << GetNode()->GetId()
                    << " relayDst=" << relayDstKmNodeId
                    << " txId=" << txId
                    << " reason=no_upstream_hop");
    }

    FinishRelayPathTxn(relayDstKmNodeId,
                       success ? "ack_forwarded_upstream_success"
                               : "ack_forwarded_upstream_fail");
  }

  HTTPMessage httpMessage;
  httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "");

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  SendToSocketPairKMS(socket, packet);
}

void
QKDKeyManagerSystemApplication::SendSourceWinnerRecommendation(uint32_t winnerDstKmNodeId,
                                                               uint64_t epochId,
                                                               double validUntilSec,
                                                               bool strictMode,
                                                               uint32_t seedPulseBits)
{
  if (winnerDstKmNodeId == 0 || winnerDstKmNodeId == GetNode()->GetId())
  {
    return;
  }

  QKDLocationRegisterEntry conn = GetController()->GetRoute(winnerDstKmNodeId);
  const uint32_t nextHop = conn.GetNextHop();

  if (nextHop == 0 || nextHop == GetNode()->GetId())
  {
    return;
  }

  Ipv4Address peerAddress = GetPeerKmAddress(nextHop);

    nlohmann::json payload;
  payload["source_node_id"] = GetNode()->GetId();
  payload["winner_dst_km_node_id"] = winnerDstKmNodeId;
  payload["epoch_id"] = epochId;
  payload["valid_until_sec"] = validUntilSec;
  payload["strict_mode"] = strictMode ? 1u : 0u;
  payload["seed_pulse_bits"] = seedPulseBits;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_winner_recommend";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = RELAY_WINNER_RECOMMEND;
  query.peerNodeId = nextHop;
  query.relay_flow_id = winnerDstKmNodeId;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  if (m_enableSourceWinnerDebugLog)
  {
        NS_LOG_UNCOND("[SRC-WINNER-SEND] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " winnerDst=" << winnerDstKmNodeId
                  << " epochId=" << epochId
                  << " validUntilSec=" << validUntilSec
                  << " strictMode=" << (strictMode ? 1 : 0)
                  << " seedPulseBits=" << seedPulseBits);
  }
}

void
QKDKeyManagerSystemApplication::ForwardSourceWinnerRecommendation(uint32_t winnerDstKmNodeId,
                                                                  uint64_t epochId,
                                                                  double validUntilSec,
                                                                  bool strictMode,
                                                                  uint32_t seedPulseBits)
{
  if (winnerDstKmNodeId == 0 || winnerDstKmNodeId == GetNode()->GetId())
  {
    return;
  }

  QKDLocationRegisterEntry conn = GetController()->GetRoute(winnerDstKmNodeId);
  const uint32_t nextHop = conn.GetNextHop();

  if (nextHop == 0 || nextHop == GetNode()->GetId())
  {
    return;
  }

  Ipv4Address peerAddress = GetPeerKmAddress(nextHop);

  nlohmann::json payload;
  payload["source_node_id"] = GetNode()->GetId();
  payload["winner_dst_km_node_id"] = winnerDstKmNodeId;
  payload["epoch_id"] = epochId;
  payload["valid_until_sec"] = validUntilSec;
  payload["strict_mode"] = strictMode ? 1u : 0u;
  payload["seed_pulse_bits"] = seedPulseBits;

  std::string headerUri = "http://" + GetAddressString(peerAddress);
  headerUri += "/api/v1/sbuffers/relay_winner_recommend";

  HTTPMessage httpMessage;
  httpMessage.CreateRequest(headerUri, "POST", payload.dump());

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  CheckSocketsKMS(peerAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
  NS_ASSERT(sendSocket);

  HttpQuery query;
  query.method_type = RELAY_WINNER_RECOMMEND;
  query.peerNodeId = nextHop;
  query.relay_flow_id = winnerDstKmNodeId;
  HttpKMSAddQuery(peerAddress, query);

  sendSocket->Send(packet);

  if (m_enableSourceWinnerDebugLog)
  {
    NS_LOG_UNCOND("[SRC-WINNER-FWD] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " winnerDst=" << winnerDstKmNodeId
                  << " epochId=" << epochId
                  << " validUntilSec=" << validUntilSec
                  << " strictMode=" << (strictMode ? 1 : 0));
  }
}

void
QKDKeyManagerSystemApplication::ProcessSourceWinnerRecommendationRequest(HTTPMessage headerIn,
                                                                         Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << headerIn.GetUri());

  nlohmann::json payload;
  try
  {
    payload = nlohmann::json::parse(headerIn.GetMessageBodyString());
  }
  catch(...)
  {
    NS_FATAL_ERROR(this << "JSON parse error!");
  }

    const uint32_t winnerDstKmNodeId = payload.value("winner_dst_km_node_id", 0u);
  const uint64_t epochId = payload.value("epoch_id", 0ull);
  const double validUntilSec = payload.value("valid_until_sec", 0.0);
  const bool strictMode = payload.value("strict_mode", 1u) != 0u;
  const uint32_t seedPulseBits = payload.value("seed_pulse_bits", 0u);

  if (winnerDstKmNodeId != 0 && validUntilSec > Simulator::Now().GetSeconds())
  {
    m_activeSourceWinnerHint.valid = true;
    m_activeSourceWinnerHint.winnerDstKmNodeId = winnerDstKmNodeId;
    m_activeSourceWinnerHint.epochId = epochId;
    m_activeSourceWinnerHint.validUntilSec = validUntilSec;
    m_activeSourceWinnerHint.strictMode = strictMode;
    m_activeSourceWinnerHint.seedPulseBits = seedPulseBits;

    // A20 message-based mode:
    // Winner recommendation only propagates the selected flow.
    // It must NOT create local path transactions on every hop.
    // Real path transaction state is created only by RELAY_PATH_BORROW request.
    if (m_enableRelayPathTargetPropagation &&
        seedPulseBits > 0)
    {
      NS_LOG_UNCOND("[A20-SRC-WINNER-NO-MIRROR] kms=" << GetNode()->GetId()
                    << " winnerDst=" << winnerDstKmNodeId
                    << " epochId=" << epochId
                    << " seedPulseBits=" << seedPulseBits
                    << " reason=message_based_path_txn");
    }

    if (m_enableSourceWinnerDebugLog)
    {
      NS_LOG_UNCOND("[SRC-WINNER-STORE] kms=" << GetNode()->GetId()
                    << " winnerDst=" << winnerDstKmNodeId
                    << " epochId=" << epochId
                    << " validUntilSec=" << validUntilSec
                    << " strictMode=" << (strictMode ? 1 : 0)
                    << " seedPulseBits=" << seedPulseBits);
    }

    ForwardSourceWinnerRecommendation(winnerDstKmNodeId,
                                      epochId,
                                      validUntilSec,
                                      strictMode,
                                      seedPulseBits);
  }

  HTTPMessage httpMessage;
  httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "");

  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
      (uint8_t*)(hMessage).c_str(),
      hMessage.size());
  NS_ASSERT(packet);

  SendToSocketPair(socket, packet);
}

bool
QKDKeyManagerSystemApplication::IsRecommendedRelayWinnerEligibleForNextHop(uint32_t winnerDstKmNodeId,
                                                                           uint32_t nextHop) const
{
  if (winnerDstKmNodeId == 0 || nextHop == 0)
  {
    return false;
  }

  auto it = m_keys_enc.find(winnerDstKmNodeId);
  if (it == m_keys_enc.end() || !it->second)
  {
    return false;
  }

  Ptr<SBuffer> cand = it->second;
  if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
  {
    return false;
  }

  QKDLocationRegisterEntry conn = GetController()->GetRoute(winnerDstKmNodeId);
  if (conn.GetNextHop() != nextHop)
  {
    return false;
  }

  if (GetRelayDeficitBits(winnerDstKmNodeId) == 0)
  {
    return false;
  }

  return true;
}

uint32_t
QKDKeyManagerSystemApplication::GetRecommendedRelayWinnerForNextHop(uint32_t nextHop) const
{
  if (!HasValidSourceWinnerHint())
  {
    return 0;
  }

  const uint32_t winnerDst = m_activeSourceWinnerHint.winnerDstKmNodeId;
  return IsRecommendedRelayWinnerEligibleForNextHop(winnerDst, nextHop)
             ? winnerDst
             : 0u;
}

uint32_t
QKDKeyManagerSystemApplication::GetSourcePreferredRelayWinnerForNextHop(uint32_t nextHop) const
{
  return GetRecommendedRelayWinnerForNextHop(nextHop);
}

uint64_t
QKDKeyManagerSystemApplication::GetRelayBorrowedBitsForDst(uint32_t relayDstKmNodeId) const
{
  auto it = m_relayBorrowedBitsByDst.find(relayDstKmNodeId);
  return (it != m_relayBorrowedBitsByDst.end()) ? it->second : 0ull;
}

uint64_t
QKDKeyManagerSystemApplication::GetRelayBelowThrBitsForDst(uint32_t relayDstKmNodeId) const
{
  auto it = m_relayBelowThrBitsByDst.find(relayDstKmNodeId);
  return (it != m_relayBelowThrBitsByDst.end()) ? it->second : 0ull;
}

uint64_t
QKDKeyManagerSystemApplication::GetRelayServedWhileBelowThrBitsForDst(uint32_t relayDstKmNodeId) const
{
  auto it = m_relayServedWhileBelowThrBitsByDst.find(relayDstKmNodeId);
  return (it != m_relayServedWhileBelowThrBitsByDst.end()) ? it->second : 0ull;
}

uint64_t
QKDKeyManagerSystemApplication::GetRelayBorrowEventsForDst(uint32_t relayDstKmNodeId) const
{
  auto it = m_relayBorrowEventsByDst.find(relayDstKmNodeId);
  return (it != m_relayBorrowEventsByDst.end()) ? it->second : 0ull;
}

uint64_t
QKDKeyManagerSystemApplication::GetRelayFlowDebtBitsForDst(uint32_t relayDstKmNodeId) const
{
  auto it = m_relayFlowDebtBits.find(relayDstKmNodeId);
  return (it != m_relayFlowDebtBits.end()) ? it->second : 0ull;
}

/*uint64_t
QKDKeyManagerSystemApplication::GetRemoteRelayUrgencyBitsForDst(uint32_t relayDstKmNodeId) const
{
  return PeekRemoteRelayUrgencyBits(relayDstKmNodeId);
}*/

uint64_t
QKDKeyManagerSystemApplication::GetRemoteRelayUrgencyBitsForDst(uint32_t relayDstKmNodeId) const
{
  auto it = m_remoteRelayUrgencyBitsByDst.find(relayDstKmNodeId);
  return (it != m_remoteRelayUrgencyBitsByDst.end()) ? it->second : 0ull;
}

void
QKDKeyManagerSystemApplication::UpdateRelayFlowDebt(uint32_t relayDstKmNodeId)
{
  if (!m_enableRelayFlowDebt)
  {
    return;
  }

  const uint32_t deficitBits = GetRelayDeficitBits(relayDstKmNodeId);

  if (deficitBits == 0)
  {
    m_relayFlowDebtBits[relayDstKmNodeId] = 0ull;
    return;
  }

  auto& debtBits = m_relayFlowDebtBits[relayDstKmNodeId];

  const uint64_t addBits =
      static_cast<uint64_t>(std::llround(
          m_relayFlowDebtGainFrac * static_cast<double>(deficitBits)));

  debtBits += addBits;

  if (debtBits > m_relayFlowDebtCapBits)
  {
    debtBits = m_relayFlowDebtCapBits;
  }
}

void
QKDKeyManagerSystemApplication::ReduceRelayFlowDebt(uint32_t relayDstKmNodeId,
                                                    uint32_t grantedBits)
{
  if (!m_enableRelayFlowDebt)
  {
    return;
  }

  auto& debtBits = m_relayFlowDebtBits[relayDstKmNodeId];

  if (grantedBits >= debtBits)
  {
    debtBits = 0ull;
  }
  else
  {
    debtBits -= grantedBits;
  }
}

void
QKDKeyManagerSystemApplication::UpdateRemoteRelayUrgency(uint32_t relayDstKmNodeId,
                                                         uint64_t urgencyBits)
{
  if (!m_enableRelayUrgencyExchange || relayDstKmNodeId == 0)
  {
    return;
  }

  if (urgencyBits > m_remoteRelayUrgencyCapBits)
  {
    urgencyBits = m_remoteRelayUrgencyCapBits;
  }

  auto& stored = m_remoteRelayUrgencyBitsByDst[relayDstKmNodeId];
  stored = urgencyBits;

  m_remoteRelayUrgencyLastUpdateSecByDst[relayDstKmNodeId] =
      Simulator::Now().GetSeconds();

  NS_LOG_UNCOND("[URG-UPDATE] kms=" << GetNode()->GetId()
  << " relayFlowId=" << relayDstKmNodeId
  << " urgencyIn=" << urgencyBits
  << " stored=" << stored
  << " time=" << Simulator::Now().GetSeconds());
}

uint64_t
QKDKeyManagerSystemApplication::PeekRemoteRelayUrgencyBits(uint32_t relayDstKmNodeId) const
{
  if (!m_enableRelayUrgencyExchange || relayDstKmNodeId == 0)
  {
    return 0ull;
  }

  auto it = m_remoteRelayUrgencyBitsByDst.find(relayDstKmNodeId);
  if (it == m_remoteRelayUrgencyBitsByDst.end())
  {
    return 0ull;
  }

  auto tsIt = m_remoteRelayUrgencyLastUpdateSecByDst.find(relayDstKmNodeId);
  if (tsIt != m_remoteRelayUrgencyLastUpdateSecByDst.end() &&
      m_remoteRelayUrgencyTtlSec > 0.0)
  {
    const double ageSec = Simulator::Now().GetSeconds() - tsIt->second;
    if (ageSec > m_remoteRelayUrgencyTtlSec)
    {
      NS_LOG_UNCOND("[URG-TTL-EXPIRE] kms=" << GetNode()->GetId()
      << " relayFlowId=" << relayDstKmNodeId
      << " ageSec=" << ageSec
      << " ttl=" << m_remoteRelayUrgencyTtlSec
      << " stored=" << it->second);
      return 0ull;
    }
  }

  return std::min<uint64_t>(it->second, m_remoteRelayUrgencyCapBits);
}

uint32_t
QKDKeyManagerSystemApplication::GetDominantRelayForNextHop(uint32_t nextHop) const
{
  uint32_t bestDst  = 0;
  uint32_t bestRate = 0;
  uint32_t bestPrio = 0;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    auto rIt = m_relayOfferedRateBps.find(candDst);
    auto pIt = m_relayPriority.find(candDst);

    const uint32_t rate = (rIt != m_relayOfferedRateBps.end()) ? rIt->second : 1u;
    const uint32_t prio = (pIt != m_relayPriority.end()) ? pIt->second : 1u;

    if (rate > bestRate ||
        (rate == bestRate && prio > bestPrio) ||
        (rate == bestRate && prio == bestPrio && (bestDst == 0 || candDst < bestDst)))
    {
      bestDst  = candDst;
      bestRate = rate;
      bestPrio = prio;
    }
  }

  return bestDst;
}

bool
QKDKeyManagerSystemApplication::PassRelayBorrowCooldown(uint32_t relayDstKmNodeId) const
{
  if (m_relayBorrowCooldownSec <= 0.0)
  {
    return true;
  }

  auto it = m_lastRelayBorrowSec.find(relayDstKmNodeId);
  if (it == m_lastRelayBorrowSec.end())
  {
    return true;
  }

  const double ageSec = Simulator::Now().GetSeconds() - it->second;
  return (ageSec >= m_relayBorrowCooldownSec);
}

/*uint32_t
QKDKeyManagerSystemApplication::ApplyDominantFlowGuard(uint32_t relayDstKmNodeId,
                                                       uint32_t nextHop,
                                                       uint32_t keySizeBits,
                                                       uint32_t candidateBits) const
{
  if (!m_enableDominantFlowGuard || candidateBits == 0)
  {
    return candidateBits;
  }

  const uint32_t dominantDst = GetDominantRelayForNextHop(nextHop);
  if (dominantDst == 0 || dominantDst == relayDstKmNodeId)
  {
    return candidateBits;
  }

  const uint32_t budgetBits = GetRelayBorrowBudgetBits(nextHop, keySizeBits);
  if (budgetBits == 0)
  {
    return 0;
  }

  uint32_t maxNonDominantBits =
      static_cast<uint32_t>(std::floor((1.0 - m_relayDominantGuardFrac) * double(budgetBits)));

  maxNonDominantBits -= (maxNonDominantBits % keySizeBits);

  return std::min(candidateBits, maxNonDominantBits);
}*/



double
QKDKeyManagerSystemApplication::GetRelayPolicyWeight(uint32_t relayDstKmNodeId,
                                                     uint32_t nextHop) const
{
  auto rateIt = m_relayOfferedRateBps.find(relayDstKmNodeId);
  auto prioIt = m_relayPriority.find(relayDstKmNodeId);

  const double myRate = (rateIt != m_relayOfferedRateBps.end())
                          ? static_cast<double>(rateIt->second)
                          : 1.0;
  const double myPrio = (prioIt != m_relayPriority.end())
                          ? static_cast<double>(prioIt->second)
                          : 1.0;

  double maxRate = 1.0;
  double maxPrio = 1.0;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    auto rIt = m_relayOfferedRateBps.find(candDst);
    auto pIt = m_relayPriority.find(candDst);

    if (rIt != m_relayOfferedRateBps.end())
      maxRate = std::max(maxRate, static_cast<double>(rIt->second));

    if (pIt != m_relayPriority.end())
      maxPrio = std::max(maxPrio, static_cast<double>(pIt->second));
  }

  const double rateNorm = myRate / maxRate;
  const double prioNorm = myPrio / maxPrio;

  NS_LOG_UNCOND("[A5.2 weight] kmsNode=" << GetNode()->GetId()
              << " relayDstKmNodeId=" << relayDstKmNodeId
              << " nextHop=" << nextHop
              << " policy=" << m_relayBorrowPolicyRaw
              << " myRate=" << myRate
              << " myPrio=" << myPrio
              << " maxRate=" << maxRate
              << " maxPrio=" << maxPrio
              << " rateNorm=" << rateNorm
              << " prioNorm=" << prioNorm);

  std::cout << "[A5.2 weight] kmsNode=" << GetNode()->GetId()
              << " relayDstKmNodeId=" << relayDstKmNodeId
              << " nextHop=" << nextHop
              << " policy=" << m_relayBorrowPolicyRaw
              << " myRate=" << myRate
              << " myPrio=" << myPrio
              << " maxRate=" << maxRate
              << " maxPrio=" << maxPrio
              << " rateNorm=" << rateNorm
              << " prioNorm=" << prioNorm << std::endl;

  switch (m_relayBorrowPolicyRaw)
  {
    case 1: // RATE
      return std::max(0.01, rateNorm);

    case 2: // PRIO
      return std::max(0.01, prioNorm);

      case 3: // HYB
      if (m_relayPriorityTieBreakerOnly)
      {
        return std::max(0.01,
                        rateNorm + m_relayPriorityTieBreakWeight * prioNorm);
      }

      return std::max(0.01,
                      m_relayHybridRateWeight * rateNorm +
                      m_relayHybridPriorityWeight * prioNorm);
    case 0: // EQ
    default:
      return 1.0;
  }
}

double
QKDKeyManagerSystemApplication::GetRelayPolicyWeightSumForNextHop(uint32_t nextHop) const
{
  double sumW = 0.0;

  for (const auto& kv : m_keys_enc)
  {
    const uint32_t candDst = kv.first;
    Ptr<SBuffer> cand = kv.second;
    if (!cand) continue;
    if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER) continue;
    if (cand->GetState() == 0) continue; // READY -> ignore

    QKDLocationRegisterEntry candConn = GetController()->GetRoute(candDst);
    if (candConn.GetNextHop() != nextHop) continue;

    sumW += GetRelayPolicyWeight(candDst, nextHop);
  }

  return (sumW > 0.0) ? sumW : 1.0;
}

uint32_t
QKDKeyManagerSystemApplication::PeekRelayPathTicketRemainingBits(uint32_t relayDstKmNodeId) const
{
  if (!m_enableRelayPathTargetPropagation || relayDstKmNodeId == 0)
  {
    return 0;
  }

  auto it = m_relayPathTicketByDst.find(relayDstKmNodeId);
  if (it == m_relayPathTicketByDst.end())
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  if (nowSec > it->second.validUntilSec || it->second.remainingBits == 0)
  {
    return 0;
  }

  return it->second.remainingBits;
}

void
QKDKeyManagerSystemApplication::ArmRelayPathTicket(uint32_t relayDstKmNodeId,
                                                   uint32_t pulseBits,
                                                   double holdSec)
{
  if (!m_enableRelayPathTargetPropagation ||
      relayDstKmNodeId == 0 ||
      pulseBits == 0)
  {
    return;
  }

  const double nowSec = Simulator::Now().GetSeconds();

  // Keep the path ticket alive longer than one feeder cooldown so that
  // downstream owner-assist on the next hop has a realistic chance to
  // observe and forward the inherited remainingBits.
  //
  // Minimal safe choice for current A18 debug:
  // hold the ticket for at least 3 feeder cooldown windows.
  const double effectiveHoldSec =
      std::max(holdSec, 3.0 * m_relayFeederBorrowCooldownSec);

  RelayPathTicketState& st = m_relayPathTicketByDst[relayDstKmNodeId];
  st.pulseBits = pulseBits;
  st.remainingBits = pulseBits;
  st.validUntilSec = nowSec + effectiveHoldSec;

  NS_LOG_UNCOND("[A18-PATH-TICKET-ARM] kms=" << GetNode()->GetId()
                << " relayDst=" << relayDstKmNodeId
                << " pulseBits=" << pulseBits
                << " remainingBits=" << st.remainingBits
                << " holdSec=" << holdSec
                << " effectiveHoldSec=" << effectiveHoldSec
                << " validUntil=" << st.validUntilSec);
}

void
QKDKeyManagerSystemApplication::ConsumeRelayPathTicketBits(uint32_t relayDstKmNodeId,
                                                           uint32_t usedBits)
{
  if (!m_enableRelayPathTargetPropagation ||
      relayDstKmNodeId == 0 ||
      usedBits == 0)
  {
    return;
  }

  auto it = m_relayPathTicketByDst.find(relayDstKmNodeId);
  if (it == m_relayPathTicketByDst.end())
  {
    return;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  if (nowSec > it->second.validUntilSec)
  {
    return;
  }

  const uint32_t beforeBits = it->second.remainingBits;
  const uint32_t consumedBits = std::min(beforeBits, usedBits);

  it->second.remainingBits -= consumedBits;

  if (it->second.remainingBits == 0)
  {
    it->second.validUntilSec = nowSec;
  }

  NS_LOG_UNCOND("[A18-PATH-TICKET-CONSUME] kms=" << GetNode()->GetId()
                << " relayDst=" << relayDstKmNodeId
                << " usedBits=" << consumedBits
                << " remainingBeforeBits=" << beforeBits
                << " remainingAfterBits=" << it->second.remainingBits
                << " validUntil=" << it->second.validUntilSec);
}


uint32_t
QKDKeyManagerSystemApplication::GetRelayBorrowBudgetBits(uint32_t nextHop,
                                                         uint32_t keySizeBits) const
{
  Ptr<QBuffer> qBuffer = const_cast<QKDKeyManagerSystemApplication*>(this)->GetQBuffer(nextHop);
  NS_ASSERT(qBuffer);

  const uint32_t relayWindowBits = qBuffer->GetRelayBorrowWindowBits();
  const uint32_t relayServeableBits =
      qBuffer->GetServeableBits(QBuffer::ServeReason::RELAY_FEED);

  uint32_t budgetBits =
      static_cast<uint32_t>(std::floor(m_relayBorrowBudgetFrac * double(relayWindowBits)));

  budgetBits = std::min(budgetBits, relayServeableBits);

  uint32_t batchCapBits = m_relayBorrowBatchCapBits;
  if (batchCapBits == 0)
  {
    batchCapBits = keySizeBits; // default = 1 key
  }

  if (batchCapBits > 0)
  {
    batchCapBits -= (batchCapBits % keySizeBits);
    if (batchCapBits == 0) batchCapBits = keySizeBits;
    budgetBits = std::min(budgetBits, batchCapBits);
  }

  budgetBits -= (budgetBits % keySizeBits);

  if (budgetBits == 0 && relayServeableBits >= keySizeBits)
  {
    budgetBits = keySizeBits;
  }

  return budgetBits;
}


bool
QKDKeyManagerSystemApplication::HasRelayPathTxn(uint32_t relayDstKmNodeId) const
{
  if (!m_enableRelayPathTargetPropagation || relayDstKmNodeId == 0)
  {
    return false;
  }

  auto it = m_relayPathTxnByDst.find(relayDstKmNodeId);
  if (it == m_relayPathTxnByDst.end())
  {
    return false;
  }

  const RelayPathTxnState& st = it->second;

  if (!st.active)
  {
    return false;
  }

  const double nowSec = Simulator::Now().GetSeconds();
  if (nowSec > st.validUntilSec)
  {
    return false;
  }

  // A20 message-based mode:
  // Even if the local ticket has already been consumed, the transaction
  // must remain active while this KMS is waiting for ACK.
  if (st.waitingAck)
  {
    return true;
  }

  return (PeekRelayPathTicketRemainingBits(relayDstKmNodeId) > 0);
}

bool
QKDKeyManagerSystemApplication::IsRelayPathTxnHolder(uint32_t relayDstKmNodeId) const
{
  if (!HasRelayPathTxn(relayDstKmNodeId))
  {
    return false;
  }

  auto it = m_relayPathTxnByDst.find(relayDstKmNodeId);
  if (it == m_relayPathTxnByDst.end())
  {
    return false;
  }

  return (it->second.holderKmNodeId == GetNode()->GetId());
}

void
QKDKeyManagerSystemApplication::StartRelayPathTxn(uint32_t relayDstKmNodeId,
                                                  uint32_t pulseBits,
                                                  uint32_t holderKmNodeId,
                                                  double holdSec,
                                                  uint64_t txId,
                                                  uint32_t originKmNodeId,
                                                  uint32_t upstreamKmNodeId,
                                                  uint32_t downstreamKmNodeId)
{
  if (!m_enableRelayPathTargetPropagation ||
      relayDstKmNodeId == 0 ||
      pulseBits == 0 ||
      holderKmNodeId == 0)
  {
    return;
  }

  const double nowSec = Simulator::Now().GetSeconds();

  // Conservative first phase:
  // keep the transaction active longer than one hop cooldown so that
  // root-like re-issuance is blocked while the pulse is still moving downstream.
  const double effectiveHoldSec =
      std::max(holdSec, 6.0 * m_relayFeederBorrowCooldownSec);

  RelayPathTxnState& st = m_relayPathTxnByDst[relayDstKmNodeId];

  uint32_t nextStageSeq = st.stageSeq + 1;
  if (!st.active)
  {
    nextStageSeq = 1;
  }

  st.active = true;
  st.relayDstKmNodeId = relayDstKmNodeId;
  st.pulseBits = pulseBits;
  st.holderKmNodeId = holderKmNodeId;
  st.stageSeq = nextStageSeq;

  if (txId != 0)
  {
    st.txId = txId;
  }
  else if (st.txId == 0)
  {
    st.txId = AllocateRelayPathTxnId();
  }

  if (originKmNodeId != 0)
  {
    st.originKmNodeId = originKmNodeId;
  }
  else if (st.originKmNodeId == 0)
  {
    st.originKmNodeId = GetNode()->GetId();
  }

  st.upstreamKmNodeId = upstreamKmNodeId;
  st.downstreamKmNodeId = downstreamKmNodeId;
  st.waitingAck = true;

  st.startedSec = nowSec;
  st.validUntilSec = nowSec + effectiveHoldSec;

  NS_LOG_UNCOND("[A18-PATH-TXN-START] kms=" << GetNode()->GetId()
                << " relayDst=" << relayDstKmNodeId
                << " pulseBits=" << pulseBits
                << " holderKmNodeId=" << holderKmNodeId
                << " stageSeq=" << st.stageSeq
                << " holdSec=" << holdSec
                << " effectiveHoldSec=" << effectiveHoldSec
                << " validUntil=" << st.validUntilSec
                << " txId=" << st.txId
                << " origin=" << st.originKmNodeId
                << " upstream=" << st.upstreamKmNodeId
                << " downstream=" << st.downstreamKmNodeId
                << " waitingAck=" << (st.waitingAck ? 1 : 0));
}

void
QKDKeyManagerSystemApplication::FinishRelayPathTxn(uint32_t relayDstKmNodeId,
                                                   const std::string& reason)
{
  if (!m_enableRelayPathTargetPropagation || relayDstKmNodeId == 0)
  {
    return;
  }

  auto it = m_relayPathTxnByDst.find(relayDstKmNodeId);
  if (it == m_relayPathTxnByDst.end())
  {
    return;
  }

  const uint64_t oldTxId = it->second.txId;
  const uint32_t oldOrigin = it->second.originKmNodeId;
  const uint32_t oldUpstream = it->second.upstreamKmNodeId;
  const uint32_t oldDownstream = it->second.downstreamKmNodeId;

  it->second.active = false;
  it->second.waitingAck = false;
  it->second.validUntilSec = Simulator::Now().GetSeconds();

  // A20 message-based cleanup:
  // Finished transaction must not be reused by a later stale owner-assist stage.
  it->second.txId = 0;
  it->second.originKmNodeId = 0;
  it->second.upstreamKmNodeId = 0;
  it->second.downstreamKmNodeId = 0;
  it->second.pulseBits = 0;
  it->second.holderKmNodeId = 0;
  it->second.lastFromKmNodeId = 0;
  it->second.lastToKmNodeId = 0;
  it->second.requestedBits = 0;
  it->second.committedBits = 0;
  it->second.stageResult = RelayPathStageResult::NONE;

  NS_LOG_UNCOND("[A18-PATH-TXN-FINISH] kms=" << GetNode()->GetId()
                << " relayDst=" << relayDstKmNodeId
                << " oldTxId=" << oldTxId
                << " oldOrigin=" << oldOrigin
                << " oldUpstream=" << oldUpstream
                << " oldDownstream=" << oldDownstream
                << " reason=" << reason);
}

bool
QKDKeyManagerSystemApplication::HasAnyActiveRelayPathTxn() const
{
  if (!m_enableRelayPathTargetPropagation)
  {
    return false;
  }

  const double nowSec = Simulator::Now().GetSeconds();

  for (const auto& kv : m_relayPathTxnByDst)
  {
    const uint32_t relayDst = kv.first;
    const RelayPathTxnState& st = kv.second;

    if (!st.active || nowSec > st.validUntilSec)
    {
      continue;
    }

    if (st.waitingAck)
    {
      return true;
    }

    if (PeekRelayPathTicketRemainingBits(relayDst) > 0)
    {
      return true;
    }
  }

  return false;
}

uint32_t
QKDKeyManagerSystemApplication::GetAnyActiveRelayPathTxnDst() const
{
  if (!m_enableRelayPathTargetPropagation)
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();

  for (const auto& kv : m_relayPathTxnByDst)
  {
    const uint32_t relayDst = kv.first;
    const RelayPathTxnState& st = kv.second;

    if (!st.active || nowSec > st.validUntilSec)
    {
      continue;
    }

    if (st.waitingAck ||
        PeekRelayPathTicketRemainingBits(relayDst) > 0)
    {
      return relayDst;
    }
  }

  return 0;
}



uint32_t
QKDKeyManagerSystemApplication::GetActiveRelayPathTxnDstForNextHop(uint32_t nextHop) const
{
  if (!m_enableRelayPathTargetPropagation || nextHop == 0)
  {
    return 0;
  }

  const double nowSec = Simulator::Now().GetSeconds();

  if (m_enableSourceWinnerRecommendation &&
    HasValidSourceWinnerHint())
  {
    const uint32_t hintedDst = m_activeSourceWinnerHint.winnerDstKmNodeId;

    auto it = m_relayPathTxnByDst.find(hintedDst);
    if (it != m_relayPathTxnByDst.end() &&
        it->second.active &&
        nowSec <= it->second.validUntilSec &&
        (it->second.waitingAck ||
        PeekRelayPathTicketRemainingBits(hintedDst) > 0))
    {
      return hintedDst;
    }
  }

  uint32_t activeDst = 0;

  for (const auto& kv : m_relayPathTxnByDst)
  {
    const uint32_t relayDst = kv.first;
    const RelayPathTxnState& st = kv.second;

    if (!st.active || nowSec > st.validUntilSec)
    {
      continue;
    }

    if (!st.waitingAck &&
    PeekRelayPathTicketRemainingBits(relayDst) == 0)
    {
      continue;
    }

    if (activeDst != 0 && activeDst != relayDst)
    {
      return 0;
    }

    activeDst = relayDst;
  }

  return activeDst;
}


static const char*
RelayPathStageResultToString(ns3::QKDKeyManagerSystemApplication::RelayPathStageResult r)
{
  switch (r)
  {
    case ns3::QKDKeyManagerSystemApplication::RelayPathStageResult::SUCCESS:
      return "SUCCESS";
    case ns3::QKDKeyManagerSystemApplication::RelayPathStageResult::PARTIAL:
      return "PARTIAL";
    case ns3::QKDKeyManagerSystemApplication::RelayPathStageResult::FAIL:
      return "FAIL";
    default:
      return "NONE";
  }
}

void
QKDKeyManagerSystemApplication::RecordRelayPathTxnStage(uint32_t relayDstKmNodeId,
                                                        uint32_t fromKmNodeId,
                                                        uint32_t toKmNodeId,
                                                        uint32_t requestedBits,
                                                        uint32_t committedBits)
{
  if (!m_enableRelayPathTargetPropagation || relayDstKmNodeId == 0)
  {
    return;
  }

  RelayPathTxnState& st = m_relayPathTxnByDst[relayDstKmNodeId];
  st.relayDstKmNodeId = relayDstKmNodeId;
  st.lastFromKmNodeId = fromKmNodeId;
  st.lastToKmNodeId = toKmNodeId;
  st.requestedBits = requestedBits;
  st.committedBits = committedBits;

  if (committedBits == 0)
  {
    st.stageResult = RelayPathStageResult::FAIL;
  }
  else if (requestedBits > 0 && committedBits < requestedBits)
  {
    st.stageResult = RelayPathStageResult::PARTIAL;
  }
  else
  {
    st.stageResult = RelayPathStageResult::SUCCESS;
  }

  NS_LOG_UNCOND("[A18-PATH-TXN-STAGE] kms=" << GetNode()->GetId()
                << " relayDst=" << relayDstKmNodeId
                << " fromKmNodeId=" << fromKmNodeId
                << " toKmNodeId=" << toKmNodeId
                << " requestedBits=" << requestedBits
                << " committedBits=" << committedBits
                << " result=" << RelayPathStageResultToString(st.stageResult));
}

uint32_t
QKDKeyManagerSystemApplication::GetRelayAllocatedBorrowBits(uint32_t relayDstKmNodeId,
                                                            uint32_t nextHop,
                                                            uint32_t keySizeBits,
                                                            uint32_t requestedBits)
{
  const uint32_t budgetBits = GetRelayBorrowBudgetBits(nextHop, keySizeBits);
  if (budgetBits == 0 || requestedBits == 0)
  {
    return 0;
  }

  if (!PassRelayBorrowCooldown(relayDstKmNodeId))
  {
    return 0;
  }

  if (!PassRelayFeederCooldown(nextHop))
  {
    return 0;
  }

  uint32_t winnerDst = 0;

  if (m_enablePeriodicRelayBorrowTicket)
  {
    // In clean ticket mode, borrow is allowed only for the currently armed ticket winner.
    winnerDst = GetRelayArbitrationWinnerForNextHop(nextHop);

    if (winnerDst == 0 || winnerDst != relayDstKmNodeId)
    {
      return 0;
    }
  }
  else if (m_enableRelayFixedWinnerDebug && m_relayFixedWinnerDst != 0)
  {
    winnerDst = m_relayFixedWinnerDst;

    if (winnerDst != relayDstKmNodeId)
    {
      return 0;
    }
  }
  else
  {
    winnerDst = relayDstKmNodeId;

    const uint32_t arbitrationWinnerDst =
        GetRelayArbitrationWinnerForNextHop(nextHop);

    if (arbitrationWinnerDst != 0)
    {
      winnerDst = arbitrationWinnerDst;
    }

    if (winnerDst != 0 && winnerDst != relayDstKmNodeId)
    {
      return 0;
    }
  }

  /*uint32_t grantBits = std::min(requestedBits, budgetBits);
  grantBits -= (grantBits % keySizeBits);

  if (grantBits == 0 &&
      requestedBits >= keySizeBits &&
      budgetBits >= keySizeBits)
  {
    grantBits = keySizeBits;
  }

  return grantBits;*/

  uint32_t grantBits = std::min(requestedBits, budgetBits);
  grantBits -= (grantBits % keySizeBits);

  if (grantBits == 0 &&
      requestedBits >= keySizeBits &&
      budgetBits >= keySizeBits)
  {
    grantBits = keySizeBits;
  }

  const uint32_t activePathRemainingBits =
      PeekRelayPathTicketRemainingBits(relayDstKmNodeId);

  if (activePathRemainingBits != 0)
  {
    const uint32_t beforePathClampBits = grantBits;

    grantBits = std::min(grantBits, activePathRemainingBits);
    grantBits -= (grantBits % keySizeBits);

    if (grantBits == 0 &&
        activePathRemainingBits >= keySizeBits &&
        budgetBits >= keySizeBits &&
        requestedBits >= keySizeBits)
    {
      grantBits = keySizeBits;
    }

    NS_LOG_UNCOND("[A18-PATH-TICKET-APPLY] kms=" << GetNode()->GetId()
                  << " nextHop=" << nextHop
                  << " relayDst=" << relayDstKmNodeId
                  << " requestedBits=" << requestedBits
                  << " budgetBits=" << budgetBits
                  << " activePathRemainingBits=" << activePathRemainingBits
                  << " grantBeforePathClampBits=" << beforePathClampBits
                  << " grantAfterPathClampBits=" << grantBits);
  }

  // Hard floor clamp:
  // never allow relay borrow to push the feeder QBuffer below the configured floor.
  Ptr<QBuffer> hardFloorQBuffer = GetQBuffer(nextHop);
  NS_ASSERT(hardFloorQBuffer);

  uint32_t alignedHardFloorBits = m_relayHardFloorBits;
  if (alignedHardFloorBits % keySizeBits != 0)
  {
    alignedHardFloorBits =
        ((alignedHardFloorBits + keySizeBits - 1) / keySizeBits) * keySizeBits;
  }

  const uint32_t qLevelBeforeBits = hardFloorQBuffer->GetBitCount();

  uint32_t hardFloorHeadroomBits = 0;
  if (qLevelBeforeBits > alignedHardFloorBits)
  {
    hardFloorHeadroomBits = qLevelBeforeBits - alignedHardFloorBits;
    hardFloorHeadroomBits -= (hardFloorHeadroomBits % keySizeBits);
  }

  const uint32_t beforeHardFloorClampBits = grantBits;
  grantBits = std::min(grantBits, hardFloorHeadroomBits);
  grantBits -= (grantBits % keySizeBits);

  NS_LOG_UNCOND("[A18-HARD-FLOOR-CLAMP] kms=" << GetNode()->GetId()
                << " nextHop=" << nextHop
                << " relayDst=" << relayDstKmNodeId
                << " qLevelBeforeBits=" << qLevelBeforeBits
                << " configuredHardFloorBits=" << m_relayHardFloorBits
                << " alignedHardFloorBits=" << alignedHardFloorBits
                << " hardFloorHeadroomBits=" << hardFloorHeadroomBits
                << " grantBeforeHardFloorClampBits=" << beforeHardFloorClampBits
                << " grantAfterHardFloorClampBits=" << grantBits);

  return grantBits;

}


void
QKDKeyManagerSystemApplication::RegisterQKDModule(
  uint32_t dstId,
  std::string moduleId
)
{
  NS_LOG_FUNCTION(this << dstId << moduleId);
  m_qkdmodules.insert(std::make_pair(moduleId, dstId) );
}

Ptr<QBuffer>
QKDKeyManagerSystemApplication::GetQBuffer(uint32_t remoteKmNodeId, std::string type)
{
  NS_LOG_FUNCTION(this << remoteKmNodeId);
 
  for (auto it = m_qbuffers.begin(); it != m_qbuffers.end(); ++it) 
  {
    Ptr<QBuffer> qbuffer = it->second; 
    if(it->first == remoteKmNodeId && qbuffer->GetInstanceTypeId().GetName() == type)
    {
      return qbuffer;
    }
  }
  NS_FATAL_ERROR(this << "Buffer not found!"); 

  return nullptr;
}

/**
 * ********************************************************************************************
 *        SOCKET functions
 * ********************************************************************************************
 */

Ptr<Socket>
QKDKeyManagerSystemApplication::GetSocket() const
{
  NS_LOG_FUNCTION(this);
  return m_sinkSocket;
}

void
QKDKeyManagerSystemApplication::SetSocket(std::string type, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << type << socket);
  m_sinkSocket = socket;
}

void
QKDKeyManagerSystemApplication::DoDispose()
{
  NS_LOG_FUNCTION(this);
  if(m_sinkSocket) {
    //m_sinkSocket->Close();
    m_sinkSocket = nullptr;
  }

  std::map<Ipv4Address, std::pair<Ptr<Socket>, Ptr<Socket> > >::iterator it;
  for( it = m_socketPairsKMS.begin(); !(it == m_socketPairsKMS.end());  it++ ){
    if(it->second.first) {
      //it->second.first->Close();
      it->second.first = nullptr;
    }
    if(it->second.second) {
      //it->second.second->Close();
      it->second.second = nullptr;
    }
  }
  Application::DoDispose();
}

void
QKDKeyManagerSystemApplication::HandleAccept(Ptr<Socket> s, const Address& from)
{
  NS_LOG_FUNCTION(this << s << from << InetSocketAddress::ConvertFrom(from).GetIpv4());
  s->SetRecvCallback(MakeCallback(&QKDKeyManagerSystemApplication::HandleRead, this));
}

void
QKDKeyManagerSystemApplication::HandleAcceptKMSs(Ptr<Socket> s, const Address& from)
{
  NS_LOG_FUNCTION(this
    << s
    << from
    << InetSocketAddress::ConvertFrom(from).GetIpv4()
    << InetSocketAddress::ConvertFrom(from).GetPort()
  );

  s->SetRecvCallback(MakeCallback(&QKDKeyManagerSystemApplication::HandleReadKMSs, this));

  //Check is it necessary to create response socket
  Ipv4Address destKMS = InetSocketAddress::ConvertFrom(from).GetIpv4();
  auto it = m_socketPairsKMS.find(destKMS);
  if( it != m_socketPairsKMS.end() )
      it->second.first = s; //Set receiving socket
  else{
    Ptr<Socket> sendSocket = 0;
    m_socketPairsKMS.insert(
      std::make_pair(
        destKMS,
        std::make_pair(s, sendSocket)
      )
    );
  }

  CheckSocketsKMS(destKMS);

}

void
QKDKeyManagerSystemApplication::ConnectionSucceeded(Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << socket);
    NS_LOG_FUNCTION(this << "QKDKeyManagerSystemApplication Connection succeeded");

    std::map<Ptr<Socket>, Ptr<Packet> >::iterator j;
    for(j = m_packetQueues.begin(); !(j == m_packetQueues.end()); j++){
      if(j->first == socket){
        uint32_t response = j->first->Send(j->second);
        response = j->first->Send(j->second);
        m_txTrace(j->second);
        m_packetQueues.erase(j);
        NS_LOG_FUNCTION(this << j->first << "Sending packet from the queue!" << response );
      }
    }
}

void
QKDKeyManagerSystemApplication::ConnectionSucceededKMSs(Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << socket);
    NS_LOG_FUNCTION(this << "QKDKeyManagerSystemApplication KMSs Connection succeeded");
}

void
QKDKeyManagerSystemApplication::ConnectionFailed(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);
  NS_LOG_FUNCTION(this << "QKDKeyManagerSystemApplication, Connection Failed");
}

void
QKDKeyManagerSystemApplication::ConnectionFailedKMSs(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);
  NS_LOG_FUNCTION(this << "QKDKeyManagerSystemApplication, Connection Failed");
}

void
QKDKeyManagerSystemApplication::DataSend(Ptr<Socket> s, uint32_t par)
{
    NS_LOG_FUNCTION(this << s << par );
}

void
QKDKeyManagerSystemApplication::DataSendKMSs(Ptr<Socket> s , uint32_t par)
{
    NS_LOG_FUNCTION(this << s << par);
}

void
QKDKeyManagerSystemApplication::HandlePeerClose(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);
}

void
QKDKeyManagerSystemApplication::HandlePeerCloseKMSs(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);
}

void
QKDKeyManagerSystemApplication::HandlePeerError(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);
}

void
QKDKeyManagerSystemApplication::HandlePeerErrorKMSs(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);
}

void
QKDKeyManagerSystemApplication::SendToSocketPair(Ptr<Socket> socket, Ptr<Packet> packet)
{
  NS_LOG_FUNCTION( this << socket);

  //check if socket is connected
  //https://www.nsnam.org/doxygen/classns3_1_1_socket.html#a78a3c37a539d2e70869bb82cc60fbb09
  Address connectedAddress;

  //send the packet only if connected!
  if(socket->GetPeerName(connectedAddress) == 0){
    socket->Send(packet);
    m_txTrace(packet);
    NS_LOG_FUNCTION(this << packet->GetUid() << "sent via socket " << socket);
  //otherwise wait in the queue
  }else{
    m_packetQueues.insert( std::make_pair(  socket ,  packet) );
    NS_LOG_FUNCTION(this << packet->GetUid() << "enqued for socket " << socket);
  }
}

void
QKDKeyManagerSystemApplication::SendToSocketPairKMS(Ptr<Socket> socket, Ptr<Packet> packet)
{
    NS_LOG_FUNCTION( this << socket );

    std::map<Ipv4Address, std::pair<Ptr<Socket>, Ptr<Socket> > >::iterator it;
    for( it = m_socketPairsKMS.begin(); !(it == m_socketPairsKMS.end());  it++ )
      //we do not have info about KMS destination address ?
      if( it->second.first == socket )
      {
        Ptr<Socket> sendingSocket = it->second.second;
        sendingSocket->Send(packet);
        NS_LOG_FUNCTION( this << "Packet ID" << packet->GetUid() << "Sending socket" << sendingSocket );
      }
}

void
QKDKeyManagerSystemApplication::CheckSocketsKMS(Ipv4Address kmsDstAddress)
{
  NS_LOG_FUNCTION( this << kmsDstAddress );
  //Local KMS should create socket to send data to peer KMS
  //Local KMS should check if the socket for this connection already exists?
  //Local KMS can have connections to multiple KMS systems - neighbor and distant KMSs
  auto i = m_socketPairsKMS.find( kmsDstAddress );

  if(i == m_socketPairsKMS.end()){
    NS_LOG_FUNCTION( this << "No connection between KMS defined!"); //@toDo: include HTTP response!
    EstablishKMLinkSockets(kmsDstAddress);
    CheckSocketsKMS(kmsDstAddress);
  }else{

    std::pair<Ptr<Socket>, Ptr<Socket> > pair = i->second;
    if(!pair.second){

      NS_LOG_FUNCTION(this << "Let's create a new send socket to reach KMS!");

      Ptr<Socket> sendSocket;
      Ptr<Socket> sinkSocket = pair.first;

      if(sinkSocket->GetSocketType() != Socket::NS3_SOCK_STREAM &&
          sinkSocket->GetSocketType() != Socket::NS3_SOCK_SEQPACKET)
      {
        NS_LOG_FUNCTION("Create UDP socket!");
        sendSocket = Socket::CreateSocket(GetNode(), UdpSocketFactory::GetTypeId() );
      }else{
        NS_LOG_FUNCTION("Create TCP socket!");
        sendSocket = Socket::CreateSocket(GetNode(), TcpSocketFactory::GetTypeId() );
        //disable Nagle’s algorithm
        sendSocket->SetAttribute("TcpNoDelay", BooleanValue(true));  
      }
      //sendSocket->ShutdownRecv();
      sendSocket->SetConnectCallback(
        MakeCallback(&QKDKeyManagerSystemApplication::ConnectionSucceededKMSs, this),
        MakeCallback(&QKDKeyManagerSystemApplication::ConnectionFailedKMSs, this));
      sendSocket->SetDataSentCallback( MakeCallback(&QKDKeyManagerSystemApplication::DataSendKMSs, this));

      InetSocketAddress peerAddress = InetSocketAddress(
        kmsDstAddress,
        8080
      );
      sendSocket->Bind();
      sendSocket->Connect( peerAddress );

      //update socket pair entry
      i->second.second = sendSocket;

      NS_LOG_FUNCTION(this
        << "Create the send socket " << sendSocket
        << " from KMS to KMS which is on " << kmsDstAddress
      );

    }else{
      NS_LOG_FUNCTION(this << "Socket to peer KMS exist. No action required");
    }

  }
}

Ptr<Socket>
QKDKeyManagerSystemApplication::GetSendSocketKMS(Ipv4Address kmsDstAddress)
{
  NS_LOG_FUNCTION( this << kmsDstAddress );
  //Local KMS should create socket to send data to peer KMS
  //Local KMS should check if the socket for this connection already exists?
  //Local KMS can have connections to multiple KMS systems - neighbor and distant KMSs
  auto i = m_socketPairsKMS.find( kmsDstAddress );

  if(i == m_socketPairsKMS.end()){

    NS_FATAL_ERROR( this << "No connection between KMS defined!"); //@toDo: include HTTP response!
    return NULL;

  } else {

    std::pair<Ptr<Socket>, Ptr<Socket> > pair = i->second;
    NS_ASSERT(pair.first);
    NS_ASSERT(pair.second);
    Ptr<Socket> sendSocket = pair.second;

    return sendSocket;
  }
}


void
QKDKeyManagerSystemApplication::HandleRead(Ptr<Socket> socket)
{

  NS_LOG_FUNCTION(this << socket);

  Ptr<Packet> packet;
  Address from;
  while((packet = socket->RecvFrom(from)))
  {
      if(packet->GetSize() == 0)
      { //EOF
        break;
      }

      m_totalRx += packet->GetSize();
      NS_LOG_FUNCTION(this << packet << "PACKETID: " << packet->GetUid() << " of size: " << packet->GetSize() );

      if(InetSocketAddress::IsMatchingType(from))
      {
          NS_LOG_FUNCTION(this << "At time " << Simulator::Now().GetSeconds()
                   << "s KMS received packet ID: "
                   <<  packet->GetUid() << " of "
                   <<  packet->GetSize() << " bytes from "
                   << InetSocketAddress::ConvertFrom(from).GetIpv4()
                   << " port " << InetSocketAddress::ConvertFrom(from).GetPort()
                   << " total Rx " << m_totalRx << " bytes");
      }

      m_rxTrace(packet, from);
      PacketReceived(packet, from, socket);
  }
}

void
QKDKeyManagerSystemApplication::HandleReadKMSs(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << socket);

  Ptr<Packet> packet;
  Address from;
  while((packet = socket->RecvFrom(from)))
  {
      if(packet->GetSize() == 0)
      { //EOF
        break;
      }

      m_totalRxKMSs += packet->GetSize();
      NS_LOG_FUNCTION(this << packet << "PACKETID: " << packet->GetUid() << " of size: " << packet->GetSize() );

      if(InetSocketAddress::IsMatchingType(from))
      {
          NS_LOG_FUNCTION(this << "At time " << Simulator::Now().GetSeconds()
                   << "s KMS received packet ID: "
                   <<  packet->GetUid() << " of "
                   <<  packet->GetSize() << " bytes from KMS "
                   << InetSocketAddress::ConvertFrom(from).GetIpv4()
                   << " port " << InetSocketAddress::ConvertFrom(from).GetPort()
                   << " total Rx " << m_totalRx << " bytes");
      }

      m_rxTraceKMSs(packet, from);
      PacketReceivedKMSs(packet, from, socket);
  }
}

 
void
QKDKeyManagerSystemApplication::PacketReceived(const Ptr<Packet> &p, const Address &from, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << p->GetUid() << p->GetSize() << from);

  // Buffer management per sender
  Ptr<Packet> &buffer = m_buffer[from];
  if (!buffer) buffer = Create<Packet>(0);

  buffer->AddAtEnd(p);
  NS_LOG_DEBUG("[DEBUG] Buffer after appending packet UID " << p->GetUid() << ": " << buffer->GetSize() << " bytes");

  // Parse the HTTP message
  HTTPMessageParser parser;

  while (buffer->GetSize() > 0) {
    // Copy raw buffer data into a string
    std::string bufferStr(buffer->GetSize(), '\0');
    buffer->CopyData(reinterpret_cast<uint8_t*>(&bufferStr[0]), bufferStr.size());

    // Try to extract exactly one full HTTP message
    std::string singleMessage;
    size_t messageSize = 0;
    if (!parser.TryExtractHttpMessage(bufferStr, singleMessage, messageSize)) {
      NS_LOG_DEBUG("[DEBUG] HTTP message is incomplete or fragmented, waiting for more data...");
      break;
    }

    HTTPMessage request;
    parser.Parse(&request, singleMessage);

    NS_LOG_DEBUG("[DEBUG] Parsed HTTP message:\n" << request.ToString());
    NS_LOG_DEBUG("[DEBUG] Total HTTP message size: " << messageSize);

    // Slice the packet and remove from buffer
    Ptr<Packet> completePacket = buffer->CreateFragment(0, static_cast<uint32_t>(messageSize));
    buffer->RemoveAtStart(static_cast<uint32_t>(messageSize));

    ProcessRequest(request, completePacket, socket);

    NS_LOG_DEBUG("[DEBUG] Remaining buffer size: " << buffer->GetSize());
  }
}


void
QKDKeyManagerSystemApplication::PacketReceivedKMSs(const Ptr<Packet> &p, const Address &from, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << p->GetUid() << p->GetSize() << from);

  // Retrieve or create buffer
  Ptr<Packet> &buffer = m_bufferKMS[from];
  if (!buffer)
    buffer = Create<Packet>(0);

  buffer->AddAtEnd(p);
  NS_LOG_DEBUG("[DEBUG] Buffer after adding packet UID " << p->GetUid() << ": " << buffer->GetSize() << " bytes");

  HTTPMessageParser parser;
  while (buffer->GetSize() > 0) {
    // Copy current buffer to string
    std::string bufferStr(buffer->GetSize(), '\0');
    buffer->CopyData(reinterpret_cast<uint8_t*>(&bufferStr[0]), bufferStr.size());

    // Try to extract a single HTTP message from the buffer
    std::string singleMessage;
    size_t messageSize = 0;
    if (!parser.TryExtractHttpMessage(bufferStr, singleMessage, messageSize)) {
      NS_LOG_DEBUG("[DEBUG] HTTP message is incomplete or fragmented, waiting for more data...");
      break;
    }

    // Parse the extracted message
    HTTPMessage httpMessage;
    parser.Parse(&httpMessage, singleMessage);

    NS_LOG_DEBUG("[DEBUG] Parsed HTTP headers:\n" << httpMessage.ToString());
    NS_LOG_DEBUG("[DEBUG] Parsed Content-Length: " << httpMessage.GetContentLength());
    NS_LOG_DEBUG("[DEBUG] Total HTTP message size (headers + body): " << messageSize);

    // Create packet from parsed message
    Ptr<Packet> messagePacket = buffer->CreateFragment(0, messageSize);
    buffer->RemoveAtStart(messageSize);

    ProcessPacketKMSs(httpMessage, messagePacket, socket);
    NS_LOG_DEBUG("[DEBUG] Remaining buffer size: " << buffer->GetSize());
  }
}



/**
 * ********************************************************************************************

 *        APPLICATION functions

 * ********************************************************************************************
 */

 /*
void
QKDKeyManagerSystemApplication::StartApplication() // Called at time specified by Start
{
  NS_LOG_FUNCTION(this);
  PrepareSinkSocket();
}*/

void
QKDKeyManagerSystemApplication::StartApplication() // Called at time specified by Start
{
  NS_LOG_FUNCTION(this);
  PrepareSinkSocket();

   NS_LOG_UNCOND("[A20-KMS-CONFIG] kms=" << GetNode()->GetId()
                << " relayBorrowBatchCapBits=" << m_relayBorrowBatchCapBits
                << " enableRelayPathTargetPropagation=" << (m_enableRelayPathTargetPropagation ? 1 : 0)
                << " enablePeriodicRelayBorrowTicket=" << (m_enablePeriodicRelayBorrowTicket ? 1 : 0));

  if (m_enableSourceWinnerRecommendation &&
      m_enableSourceWinnerCoordinator &&
      !m_sourceWinnerEvent.IsPending())
  {
    m_sourceWinnerEvent =
        Simulator::Schedule(Seconds(0.001),
                            &QKDKeyManagerSystemApplication::ScheduleSourceWinnerRecommendation,
                            this);
  }
}

void
QKDKeyManagerSystemApplication::PrepareSinkSocket() // Called at time specified by Start
{

  NS_LOG_FUNCTION(this);

  // Create the sink socket if not already
  if(!m_sinkSocket){
    m_sinkSocket = Socket::CreateSocket(GetNode(), m_tid);
    NS_LOG_FUNCTION(this << "Create the sink KMS socket!" << m_sinkSocket);
  }

  NS_LOG_FUNCTION(this << "Sink KMS socket listens on " << Ipv4Address::GetAny() << " and port " << m_port << " for APP requests" );
  //NS_LOG_FUNCTION(this << "Sink KMS socket listens on " << m_local << " and port " << m_port << " for APP requests" );

  //InetSocketAddress sinkAddress = InetSocketAddress(m_local, m_port);
  InetSocketAddress sinkAddress = InetSocketAddress(Ipv4Address::GetAny(), m_port);

  m_sinkSocket->Bind(sinkAddress);
  m_sinkSocket->Listen();
  //m_sinkSocket->ShutdownSend();
  m_sinkSocket->SetRecvCallback(MakeCallback(&QKDKeyManagerSystemApplication::HandleRead, this));
  m_sinkSocket->SetAcceptCallback(
    MakeNullCallback<bool, Ptr<Socket>, const Address &>(),
    MakeCallback(&QKDKeyManagerSystemApplication::HandleAccept, this)
  );
  m_sinkSocket->SetCloseCallbacks(
    MakeCallback(&QKDKeyManagerSystemApplication::HandlePeerClose, this),
    MakeCallback(&QKDKeyManagerSystemApplication::HandlePeerError, this)
  );

}

/*void
QKDKeyManagerSystemApplication::StopApplication() // Called at time specified by Stop
{
  NS_LOG_FUNCTION(this);
  if(m_sinkSocket)
  {
    m_sinkSocket->Close();
    m_sinkSocket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket> >());
  }
}*/

void
QKDKeyManagerSystemApplication::StopApplication() // Called at time specified by Stop
{
  NS_LOG_FUNCTION(this);

  if (m_sourceWinnerEvent.IsPending())
  {
    m_sourceWinnerEvent.Cancel();
  }

    PrintSBufferDiagSummary();

  if(m_sinkSocket)
  {
    m_sinkSocket->Close();
    m_sinkSocket->SetRecvCallback(MakeNullCallback<void, Ptr<Socket> >());
  }
}

void
QKDKeyManagerSystemApplication::ScheduleCheckEtsi004Association(Time t, std::string action, std::string ksid)
{
    NS_LOG_FUNCTION(this << "Scheduling new event in an attempt to fill association buffer " << ksid << " ..."); 
    if(action == "CheckEtsi004Association")
    { 
      auto it = m_scheduledChecks.find(ksid);
      if(it==m_scheduledChecks.end())
      {
        EventId event = Simulator::Schedule(t, &QKDKeyManagerSystemApplication::CheckEtsi004Association, this, ksid); 
        m_scheduledChecks.insert( std::make_pair( ksid ,  event) );
        NS_LOG_FUNCTION(this << "NEW event successfully scheduled!" << action << ksid << t);        
      } else {
        NS_LOG_FUNCTION(this << "Event already scheduled!" << action << ksid);        
      }
    }else
        NS_FATAL_ERROR(this << "Invalid action as the function input recived " << action);
}

void
QKDKeyManagerSystemApplication::ScheduleReleaseAssociation(Time t, std::string action, std::string ksid, std::string surplusKeyId, uint32_t syncIndex)
{
  NS_LOG_FUNCTION(this << "Postponing ReleaseAssociation for slave KMS!" << ksid << surplusKeyId << syncIndex << " ...");  
  if(action == "ReleaseAssociation")
  {
    auto it = m_scheduledChecks.find(ksid);
    if(it==m_scheduledChecks.end())
    {
      std::string temp = ksid + "-" + surplusKeyId + "-" + std::to_string(syncIndex);
      EventId event = Simulator::Schedule(t, &QKDKeyManagerSystemApplication::ReleaseAssociation, this, ksid, surplusKeyId, syncIndex);
      m_scheduledChecks.insert( std::make_pair( temp ,  event) );
      NS_LOG_FUNCTION(this << "NEW event successfully scheduled!" << action << ksid);        
    } else {
      NS_LOG_FUNCTION(this << "Event already scheduled!" << action << ksid);        
    }
  }else
    NS_FATAL_ERROR(this << "Invalid action as the function input recived " << action);
}

/**
 * ********************************************************************************************

 *        Southbound interface functions(ETSI 014 & ETSI 004)

 * ********************************************************************************************
 */

void
QKDKeyManagerSystemApplication::ProcessRequest(HTTPMessage headerIn, Ptr<Packet> packet, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << headerIn.GetUri() << packet->GetUid());
  NS_ASSERT(!headerIn.GetUri().empty());

  auto uriParams = ReadUri(headerIn.GetUri());
  std::string ksid, remoteAppId; //Read ksid or remoteAppId
  QKDKeyManagerSystemApplication::RequestType requestType = EMPTY;

  if(
    uriParams.size() > 3 &&
    uriParams[1] == "api" &&
    uriParams[2] == "v1" &&
    uriParams[3] == "keys"
  ){
    std::string receivedAddressStr(uriParams[0]);
    Ipv4Address receivedAddress = Ipv4Address(receivedAddressStr.c_str());  //string to IPv4Address
    if(receivedAddress != GetAddress()){
      NS_LOG_LOGIC( this << "The request is not for me!\t" << receivedAddress << "\t" << GetAddress() << "\t" << headerIn.GetUri());
      //return; //We should return, but we allow it for now to enable emulation mode!
    }
    remoteAppId = uriParams[4];
    ksid = uriParams[4];
    requestType = FetchRequestType(uriParams[5]);
  }

  if(requestType == ETSI_QKD_014_GET_STATUS)
  { 
      //Process GET_STATUS request
      QKDLocationRegisterEntry conn = GetController()->GetRoute(remoteAppId); //Get Route Info
      //@todo id1124
      NS_LOG_FUNCTION(this << "emira" << conn.GetDestinationKmNodeId());
      Ptr<SBuffer> sBuffer = GetSBuffer(conn.GetDestinationKmNodeId(), "enc");
      if(!sBuffer)
      { 
        NS_LOG_FUNCTION(this << "The S-Buffer does not exists! This is new virtual connection!");

        uint32_t srcNodeId = GetNode()->GetId();
        uint32_t dstNodeId = conn.GetDestinationKmNodeId();
        sBuffer = CreateRelaySBuffer(srcNodeId, dstNodeId, "(RELAY)");
        m_keys_enc.insert(std::make_pair(dstNodeId, sBuffer)); //Store a pointer to new sBuffer
        m_keys_dec.insert(std::make_pair(dstNodeId, sBuffer)); //Store a pointer to new sBuffer
        SBufferClientCheck(conn.GetDestinationKmNodeId()); //Start relaying keys 
      }
      NS_ASSERT(sBuffer);

            LogSBufferDiag("SBUF-DIAG",
                     "etsi014_get_status",
                     conn.GetDestinationKmNodeId(),
                     "enc",
                     sBuffer,
                     remoteAppId,
                     0);

      nlohmann::json j = { //Status data format
        {"soruce_KME_ID", GetAddressString(GetAddress())}, //Local KM Ipv4 address
        {"target_KME_ID", GetAddressString(conn.GetDestinationKmsAddress())}, //Destination KM Ipv4 address
        {"master_SAE_ID", GetController()->GetApplicationId(remoteAppId)}, //Local Application ID defined as UUID
        {"slave_SAE_ID", remoteAppId}, //Remote Application ID defined as UUID
        {"key_size", sBuffer->GetKeySize()}, //Default key size for this QKD buffer
        {"stored_key_count", sBuffer->GetSKeyCount()}, //Stored key(default size) count
        {"max_key_count", uint32_t(sBuffer->GetMmax() / sBuffer->GetKeySize())}, //Maximum key count
        {"max_key_per_request", GetMaxKeyPerRequest()}, //Defined by the KM!
        {"max_key_size", m_maxKeySize}, //Can be defined by KM! QKDBuffers should not have this limitation!
        {"min_key_size", m_minKeySize}, //Can be defined by KM! QKDBuffers should not have this limitation!
        {"max_SAE_ID_count", 0}
      };

      uint32_t sBitCountTemp = sBuffer->GetSBitCount();
      NS_LOG_FUNCTION( this << "sBuffer->GetSBitCount " << sBitCountTemp );

      HTTPMessage httpMessage; //Create response!
      httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, j.dump(), {
        {"Content-Type", "application/json; charset=utf-8"},
        {"Request URI", headerIn.GetUri() }
      });
      std::string hMessage = httpMessage.ToString();
      Ptr<Packet> packet = Create<Packet>(
       (uint8_t*)(hMessage).c_str(),
        hMessage.size()
      );
      NS_ASSERT(packet);

      NS_LOG_FUNCTION(this << "Sending response:" << uriParams[5] << "\tPacketID: " << packet->GetUid() << " of size: " << packet->GetSize() << hMessage  );
      SendToSocketPair(socket, packet);

  /*}else if(requestType == ETSI_QKD_014_GET_KEY){ //Process GET_KEY

      QKDLocationRegisterEntry conn = GetController()->GetRoute(remoteAppId); //@todo id1124
      Ptr<SBuffer> sBuffer = GetSBuffer(conn.GetDestinationKmNodeId(), "enc");  //@todo id1125
      NS_ASSERT(sBuffer);*/

    }else if(requestType == ETSI_QKD_014_GET_KEY){ //Process GET_KEY

    NS_LOG_UNCOND("[A15-ENC-REQ-BEGIN] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " uri=" << headerIn.GetUri()
                  << " remoteAppId=" << remoteAppId
                  << " packetUid=" << packet->GetUid());

    QKDLocationRegisterEntry conn = GetController()->GetRoute(remoteAppId); //@todo id1124
    Ptr<SBuffer> sBuffer = GetSBuffer(conn.GetDestinationKmNodeId(), "enc");  //@todo id1125
    NS_ASSERT(sBuffer);

    NS_LOG_UNCOND("[A15-ENC-ROUTE] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " remoteAppId=" << remoteAppId
                  << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                  << " nextHop=" << conn.GetNextHop()
                  << " hop=" << conn.GetHop());

    Ptr<QBuffer> qBuffer = nullptr;
    if (conn.GetNextHop() != 0)
    {
      qBuffer = GetQBuffer(conn.GetNextHop());
    }

    ///////////////////
    Ptr<SBuffer> dstEncSBuffer = sBuffer;

    Ptr<SBuffer> nextHopEncSBuffer = nullptr;
    if (conn.GetNextHop() != 0)
    {
      nextHopEncSBuffer = GetSBuffer(conn.GetNextHop(), "enc");
    }


    if (sBuffer)
    {
      NS_LOG_UNCOND("[A15-ENC-BUFFER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                    << " sType=" << static_cast<uint32_t>(sBuffer->GetType())
                    << " sReadyBits=" << sBuffer->GetSBitCount()
                    << " sBits=" << sBuffer->GetBitCount()
                    << " sMax=" << sBuffer->GetMmax());
    }
    else
    {
      NS_LOG_UNCOND("[A15-ENC-BUFFER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                    << " sBuffer=null");
    }

    ///
    if (nextHopEncSBuffer)
    {
      NS_LOG_UNCOND("[A15-ENC-NEXTHOP-BUFFER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                    << " nextHop=" << conn.GetNextHop()
                    << " sType=" << static_cast<uint32_t>(nextHopEncSBuffer->GetType())
                    << " sReadyBits=" << nextHopEncSBuffer->GetSBitCount()
                    << " sBits=" << nextHopEncSBuffer->GetBitCount()
                    << " sMax=" << nextHopEncSBuffer->GetMmax());
    }
    else
    {
      NS_LOG_UNCOND("[A15-ENC-NEXTHOP-BUFFER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                    << " nextHop=" << conn.GetNextHop()
                    << " sBuffer=null");
    }
    //
        NS_LOG_UNCOND("[A15-ENC-COMPARE] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " remoteAppId=" << remoteAppId
                  << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                  << " nextHop=" << conn.GetNextHop()
                  << " dstReadyBits=" << (dstEncSBuffer ? dstEncSBuffer->GetSBitCount() : 0)
                  << " dstBits=" << (dstEncSBuffer ? dstEncSBuffer->GetBitCount() : 0)
                  << " nextHopReadyBits=" << (nextHopEncSBuffer ? nextHopEncSBuffer->GetSBitCount() : 0)
                  << " nextHopBits=" << (nextHopEncSBuffer ? nextHopEncSBuffer->GetBitCount() : 0)
                  << " qBits=" << (qBuffer ? qBuffer->GetBitCount() : 0));


    if (qBuffer)
    {
      NS_LOG_UNCOND("[A15-ENC-QBUFFER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                    << " nextHop=" << conn.GetNextHop()
                    << " qBits=" << qBuffer->GetBitCount()
                    << " qThr=" << qBuffer->GetMthr()
                    << " qMin=" << qBuffer->GetMmin()
                    << " qMax=" << qBuffer->GetMmax());
    }
    else
    {
      NS_LOG_UNCOND("[A15-ENC-QBUFFER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                    << " nextHop=" << conn.GetNextHop()
                    << " qBuffer=null");
    }
          uint32_t p2ObservedApps = 0;

      if (m_enableP2SharedDstInstrumentation)
      {
        // P2 instrumentation:
        // observe how many distinct applications share the same relay destination / relay buffer
        NoteP2AppSeen(conn.GetDestinationKmNodeId(), remoteAppId);

        p2ObservedApps =
            GetP2ObservedAppCount(conn.GetDestinationKmNodeId());

        if (p2ObservedApps > 1)
        {
          NS_LOG_UNCOND("[P2-SHARED-DST-DETECTED] kms=" << GetNode()->GetId()
                        << " dstKm=" << conn.GetDestinationKmNodeId()
                        << " appId=" << remoteAppId
                        << " observedApps=" << p2ObservedApps
                        << " sBufBits=" << sBuffer->GetBitCount()
                        << " sBufMmax=" << sBuffer->GetMmax()
                        << " keySize=" << sBuffer->GetKeySize());
        }

        // P2.3 soft score-based shared-dst arbitration:
        const double p2NowSec = Simulator::Now().GetSeconds();
        const double p2MyScore =
            ComputeP2AppScore(conn.GetDestinationKmNodeId(), remoteAppId, p2NowSec);

        const bool p2DelayThisApp =
            (m_enableP2SoftArbitration && p2ObservedApps > 1) &&
            ShouldDelayP2App(conn.GetDestinationKmNodeId(), remoteAppId, p2NowSec);

        if (p2DelayThisApp)
        {
          double p2BestOtherScore = -1e18;
          auto obsIt = m_p2ObservedAppsByRelayDst.find(conn.GetDestinationKmNodeId());
          if (obsIt != m_p2ObservedAppsByRelayDst.end())
          {
            for (const auto& otherAppId : obsIt->second)
            {
              if (otherAppId == remoteAppId)
              {
                continue;
              }

              const double otherScore =
                  ComputeP2AppScore(conn.GetDestinationKmNodeId(), otherAppId, p2NowSec);

              if (otherScore > p2BestOtherScore)
              {
                p2BestOtherScore = otherScore;
              }
            }
          }

          NS_LOG_UNCOND("[P2-DELAY] kms=" << GetNode()->GetId()
                        << " dstKm=" << conn.GetDestinationKmNodeId()
                        << " appId=" << remoteAppId
                        << " observedApps=" << p2ObservedApps
                        << " sBufBits=" << sBuffer->GetBitCount()
                        << " myScore=" << p2MyScore
                        << " bestOtherScore=" << p2BestOtherScore
                        << " reason=lower_soft_p2_score");

          return;
        }
      }

      uint32_t keyNumber {1}, keySize {sBuffer->GetKeySize()}; //Set default values
      nlohmann::json jrequest; //Read request parameters
      if(headerIn.GetMethod() == HTTPMessage::HttpMethod::GET){
        int k = 6;
        while(k < int(uriParams.size())){ //Read number and size from URI
            if(uriParams[k] == "number")
              keyNumber = std::stoi(uriParams[k+1]);
            else if(uriParams[k] == "size")
              keySize = std::stoi(uriParams[k+1]); //Key size in bits!
            k += 2;
        }
        NS_LOG_FUNCTION(this << keyNumber << keySize);
      }else if(headerIn.GetMethod() == HTTPMessage::HttpMethod::POST){ //Read number and size from payload
        std::string payload = headerIn.GetMessageBodyString(); //Read payload
        try{ //Try parse JSON
            jrequest = nlohmann::json::parse(payload);
            if(jrequest.contains("number"))
                keyNumber = jrequest["number"];
            if(jrequest.contains("size"))
                keySize = uint32_t(jrequest["size"]);
        }catch(...){
            NS_FATAL_ERROR( this << "JSON parse error of the received payload: " << payload << "\t" << payload.length() );
        }
      }else{
        NS_FATAL_ERROR(this << "Invalid HTTP request method" << headerIn.GetMethod()); //@toDo: include HTTP response
      }

                  NS_LOG_UNCOND("[A15-ENC-REQ-PARAMS] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " remoteAppId=" << remoteAppId
                    << " number=" << keyNumber
                    << " sizeBits=" << keySize
                    << " totalReqBits=" << (keyNumber * keySize));

      const uint32_t getKeyRequiredBits = keyNumber * keySize;

      LogSBufferDiag("SBUF-DIAG",
                     "etsi014_get_key_before_check",
                     conn.GetDestinationKmNodeId(),
                     "enc",
                     sBuffer,
                     remoteAppId,
                     getKeyRequiredBits);

      NS_LOG_FUNCTION(this << "Validate request and probe ability to serve!");
      nlohmann::json errorDataStructure = Check014GetKeyRequest(keyNumber, keySize, sBuffer);
      HTTPMessage::HttpStatus statusCode {HTTPMessage::HttpStatus::Ok};
      std::string msg;
      if(!errorDataStructure.empty())
      { 
        NS_LOG_DEBUG(this << "We have an error. Request is not valid, or KM is unable to serve!");
        statusCode = HTTPMessage::HttpStatus::BadRequest;
        msg = errorDataStructure.dump();

        NS_LOG_UNCOND("[A15-ENC-RSP-ERROR] t=" << Simulator::Now().GetSeconds()
                      << " kms=" << GetNode()->GetId()
                      << " remoteAppId=" << remoteAppId
                      << " response=" << msg);

                NoteSBufferDiagFail("etsi014_get_key_error",
                            conn.GetDestinationKmNodeId(),
                            "enc",
                            sBuffer,
                            remoteAppId,
                            getKeyRequiredBits);
      }else{ 
        NS_LOG_FUNCTION(this << "The request is valid. KM can serve key(s)");


        //
        const bool traceA15EncDstServeKms1 =
            (GetNode()->GetId() == 1) &&
            (conn.GetDestinationKmNodeId() == 13 ||
             conn.GetDestinationKmNodeId() == 16 ||
             conn.GetDestinationKmNodeId() == 19);

        const uint32_t a15ServeBeforeReadyBits = sBuffer->GetSBitCount();
        const uint32_t a15ServeBeforeBits = sBuffer->GetBitCount();
        const uint32_t a15ServeBeforeKeys = sBuffer->GetSKeyCount();

        if (traceA15EncDstServeKms1)
        {
          NS_LOG_UNCOND("[A15-ENC-DST-SERVE-BEGIN] t=" << Simulator::Now().GetSeconds()
                        << " kms=" << GetNode()->GetId()
                        << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                        << " nextHop=" << conn.GetNextHop()
                        << " reqKeys=" << keyNumber
                        << " reqKeySizeBits=" << keySize
                        << " reqTotalBits=" << (keyNumber * keySize)
                        << " sBufReadyBitsBefore=" << a15ServeBeforeReadyBits
                        << " sBufBitsBefore=" << a15ServeBeforeBits
                        << " sBufKeysBefore=" << a15ServeBeforeKeys);
        }
        //


        std::vector<std::string> candidateSetIds {};
        std::string mergedKey, surplusKeyId;
        uint32_t targetSize = keySize*keyNumber;
        while(true)
        { 
          NS_LOG_FUNCTION(this << "Form a transform set, and a large merged key!");
          uint32_t tempTarget {0};
          if(targetSize <= sBuffer->GetKeySize())
            tempTarget = targetSize;

          Ptr<QKDKey> candidateKey = sBuffer->GetTransformCandidate(tempTarget);
          NS_ASSERT(candidateKey);

          candidateSetIds.push_back(candidateKey->GetId());
          mergedKey += candidateKey->GetKeyString();

          if(candidateKey->GetState() == QKDKey::INIT)
            surplusKeyId = candidateKey->GetId();

          if(candidateKey->GetSizeInBits() >= targetSize)
            break;
          else
            targetSize -= candidateKey->GetSizeInBits();
        }

        NS_LOG_FUNCTION(this << "Now create supply keys!");
        std::vector<std::string> supplyKeyIds {};
        std::vector<Ptr<QKDKey>> supplyKeys {};
        uint32_t k{0};
        while(k++<keyNumber)
        {
          std::string skeyId = GenerateUUID();
          std::string keyString = mergedKey.substr(0, keySize/8);
          mergedKey.erase(0, keySize/8);

          Ptr<QKDKey> tempKey = CreateObject<QKDKey>(skeyId, keyString);
          supplyKeys.push_back(tempKey);
          supplyKeyIds.push_back(skeyId);

          //Record amount of served key to the end-user application
          m_keyServedTrace(
            remoteAppId,
            tempKey->GetId(),
            tempKey->GetSizeInBits()
          );

          //
          if (traceA15EncDstServeKms1)
          {
            NS_LOG_UNCOND("[A15-ENC-DST-SERVE-KEY] t=" << Simulator::Now().GetSeconds()
                          << " kms=" << GetNode()->GetId()
                          << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                          << " servedKeyId=" << tempKey->GetId()
                          << " servedBits=" << tempKey->GetSizeInBits()
                          << " servedIndex=" << supplyKeys.size());
          }
          //

          if(sBuffer->GetType() == SBuffer::LOCAL_SBUFFER) //Then this is p2p connection!
            m_keyConsumedLink(
              GetNode()->GetId(), //Source
              conn.GetDestinationKmNodeId(), //Destination
              //tempKey->GetId(),
              tempKey->GetSizeInBits()
            );

        }

        ////////////////
        if (m_enableP2SharedDstInstrumentation)
        {
          const uint32_t p2ServedBits = keyNumber * keySize;
          NoteP2AppServed(conn.GetDestinationKmNodeId(), remoteAppId, p2ServedBits);

          if (p2ObservedApps > 1)
          {
            const uint64_t totalBitsForApp =
                m_p2ServedBitsByRelayDstApp[conn.GetDestinationKmNodeId()][remoteAppId];

            const uint64_t totalReqForApp =
                m_p2ServedRequestsByRelayDstApp[conn.GetDestinationKmNodeId()][remoteAppId];

            NS_LOG_UNCOND("[P2-SERVE] kms=" << GetNode()->GetId()
                          << " dstKm=" << conn.GetDestinationKmNodeId()
                          << " appId=" << remoteAppId
                          << " servedBitsNow=" << p2ServedBits
                          << " totalServedBitsForApp=" << totalBitsForApp
                          << " totalServeReqForApp=" << totalReqForApp
                          << " observedApps=" << p2ObservedApps
                          << " sBufBitsAfter=" << sBuffer->GetBitCount());
          }
        }
        ///////////////


        NS_ASSERT(mergedKey.empty());

        //Create response on get_key
        nlohmann::json jkeys = CreateKeyContainer(supplyKeys);

        NS_LOG_UNCOND("[A15-ENC-RSP-OK] t=" << Simulator::Now().GetSeconds()
                      << " kms=" << GetNode()->GetId()
                      << " remoteAppId=" << remoteAppId
                      << " servedKeys=" << supplyKeys.size()
                      << " sizeBits=" << keySize
                      << " totalServedBits=" << (supplyKeys.size() * keySize));

                NoteSBufferDiagServed("etsi014_get_key_ok",
                              conn.GetDestinationKmNodeId(),
                              "enc",
                              sBuffer,
                              remoteAppId,
                              supplyKeys.size() * keySize);

        if (traceA15EncDstServeKms1)
        {
          NS_LOG_UNCOND("[A15-ENC-DST-SERVE-END] t=" << Simulator::Now().GetSeconds()
                        << " kms=" << GetNode()->GetId()
                        << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                        << " servedKeys=" << supplyKeys.size()
                        << " servedBits=" << (supplyKeys.size() * keySize)
                        << " sBufReadyBitsBefore=" << a15ServeBeforeReadyBits
                        << " sBufReadyBitsAfter=" << sBuffer->GetSBitCount()
                        << " sBufBitsBefore=" << a15ServeBeforeBits
                        << " sBufBitsAfter=" << sBuffer->GetBitCount()
                        << " sBufKeysBefore=" << a15ServeBeforeKeys
                        << " sBufKeysAfter=" << sBuffer->GetSKeyCount());
        }

        msg = jkeys.dump();


        //Send skey_create message to peer KM node
        NS_LOG_FUNCTION( this << "key_size" << keySize ); //Testing @rm
        NS_LOG_FUNCTION( this << "key_number" << keyNumber);
        NS_LOG_FUNCTION( this << "supply_key_IDs" << supplyKeyIds );
        NS_LOG_FUNCTION( this << "candidate_set_IDs" << candidateSetIds );
        NS_LOG_FUNCTION( this << "surplus_key_ID" << surplusKeyId);

        //Create HTTP message transform
        nlohmann::json jtransform;
        jtransform["source_node_id"] = GetNode()->GetId();
        jtransform["target_SAE_ID"] = remoteAppId;
        jtransform["key_size"] = keySize;
        jtransform["key_number"] = keyNumber;
        for(size_t i = 0; i < supplyKeyIds.size(); i++)
          jtransform["supply_key_ID"].push_back({{"key_ID", supplyKeyIds[i]}});
        for(size_t i = 0; i < candidateSetIds.size(); i++)
          jtransform["candidate_set_ID"].push_back({{"key_ID", candidateSetIds[i]}});

        std::string msg1 = jtransform.dump();
        NS_LOG_FUNCTION( this << "Transform payload" << msg1 ); //Testing @rm
        Ipv4Address dstKms = conn.GetDestinationKmsAddress(); //Destination KMS adress
        CheckSocketsKMS(dstKms); //Check connection to peer KMS!
        Ptr<Socket> sendSocket = GetSendSocketKMS(dstKms); //Get send socket to peer KMS
        NS_ASSERT(sendSocket); //Check

        //Create packet
        std::string headerUri = "http://" + GetAddressString(dstKms);
        headerUri += "/api/v1/sbuffers/skey_create";

        HTTPMessage httpMessage;
        httpMessage.CreateRequest(headerUri, "POST", msg1);
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);

        HttpQuery httpRequest;
        httpRequest.method_type = RequestType::TRANSFORM_KEYS;
        httpRequest.peerNodeId = conn.GetDestinationKmNodeId();
        httpRequest.surplus_key_ID = surplusKeyId;
        HttpKMSAddQuery(dstKms, httpRequest); //Remember request to properly map response!

        sendSocket->Send(packet);
        NS_LOG_FUNCTION(this << "SKEY_CREATE request sent to peer KM" << packet->GetUid() << packet->GetSize());
      }

      if(sBuffer->GetType() == SBuffer::RELAY_SBUFFER || GetNode()->GetId() > conn.GetDestinationKmNodeId()){
        SBufferClientCheck(conn.GetDestinationKmNodeId());
      }

      //create packet
      HTTPMessage httpMessage;
      httpMessage.CreateResponse(statusCode, msg, {
        {"Content-Type", "application/json; charset=utf-8"},
        {"Request URI", headerIn.GetUri() }
      });
      std::string hMessage = httpMessage.ToString();
      Ptr<Packet> packet = Create<Packet>(
       (uint8_t*)(hMessage).c_str(),
        hMessage.size()
      );
      NS_ASSERT(packet);

      NS_LOG_FUNCTION(this << "\nSending PacketID: " << packet->GetUid() << " of size: " << packet->GetSize() << hMessage);

      //SendToSocketPair(socket, packet);
      Simulator::Schedule(Seconds(0.015), &QKDKeyManagerSystemApplication::SendToSocketPair, this, socket, packet);

  }else if(requestType == ETSI_QKD_014_GET_KEY_WITH_KEY_IDS){ //Process GET_KEY_WITH_KEY_IDS
      QKDLocationRegisterEntry conn = GetController()->GetRoute(remoteAppId); //@todo id1124
      Ptr<SBuffer> sBuffer = GetSBuffer(conn.GetDestinationKmNodeId(), "dec");
      NS_ASSERT(sBuffer);

      nlohmann::json jkeyIDs;
      try{
          jkeyIDs = nlohmann::json::parse(headerIn.GetMessageBodyString()); //Parse packet payload to JSON structure
      }catch(...){
          NS_FATAL_ERROR( this << "JSON parse error!" );
      }

      std::vector<std::string> keyIDs; //Vector containing keyIDs
      for(nlohmann::json::iterator it = jkeyIDs["key_IDs"].begin(); it != jkeyIDs["key_IDs"].end(); ++it)
          keyIDs.push_back((it.value())["key_ID"]); //keyIDs read from JSON

            const uint32_t getKeyIdsRequiredBits =
          keyIDs.size() * sBuffer->GetKeySize();

      LogSBufferDiag("SBUF-DIAG",
                     "etsi014_get_key_ids_before",
                     conn.GetDestinationKmNodeId(),
                     "dec",
                     sBuffer,
                     remoteAppId,
                     getKeyIdsRequiredBits);

      //Fetch keys with defined keyIDs from buffer
      std::vector<Ptr<QKDKey>> keys {};
      bool error {false};
      for(const auto &el : keyIDs){
        Ptr<QKDKey> tempKey = sBuffer->GetSupplyKey(el);
        if(tempKey){
          NS_LOG_FUNCTION(this << "krec007" << el << "succeeded");
          keys.push_back(tempKey);
          m_keyServedTrace(
            remoteAppId,
            tempKey->GetId(),
            tempKey->GetSizeInBits()
          );

          if(sBuffer->GetType() == SBuffer::LOCAL_SBUFFER) //Then this is p2p connection!
            m_keyConsumedLink(
              GetNode()->GetId(), //Source
              conn.GetDestinationKmNodeId(), //Destination
              //tempKey->GetId(),
              tempKey->GetSizeInBits()
            );

        }else
        {
          error = true;

          NS_LOG_UNCOND("[SBUF-DIAG-GETKEYIDS-MISS] t=" << Simulator::Now().GetSeconds()
                        << " kms=" << GetNode()->GetId()
                        << " remoteAppId=" << remoteAppId
                        << " dstKmNodeId=" << conn.GetDestinationKmNodeId()
                        << " direction=dec"
                        << " type=" << GetSBufferTypeName(sBuffer)
                        << " missingKeyId=" << el
                        << " readyBits=" << sBuffer->GetSBitCount()
                        << " totalBits=" << sBuffer->GetBitCount());
        }

      }

      std::string msg;
      HTTPMessage::HttpStatus statusCode {HTTPMessage::HttpStatus::Ok};
      if(!error){
        nlohmann::json jkeys = CreateKeyContainer(keys);
        msg = jkeys.dump();

        NoteSBufferDiagServed("etsi014_get_key_ids_ok",
                              conn.GetDestinationKmNodeId(),
                              "dec",
                              sBuffer,
                              remoteAppId,
                              keys.size() * sBuffer->GetKeySize());

      }else{
        statusCode = HTTPMessage::HttpStatus::BadRequest;
        msg = nlohmann::json{ {"message", "key not found"} }.dump();
        NS_LOG_FUNCTION(this << msg);

        NoteSBufferDiagFail("etsi014_get_key_ids_error",
                            conn.GetDestinationKmNodeId(),
                            "dec",
                            sBuffer,
                            remoteAppId,
                            getKeyIdsRequiredBits);
      }

      //create packet
      HTTPMessage httpMessage;
      httpMessage.CreateResponse(statusCode, msg, {
        {"Content-Type", "application/json; charset=utf-8"},
        {"Request URI", headerIn.GetUri() }
      });

      std::string hMessage = httpMessage.ToString();
      Ptr<Packet> packet = Create<Packet>(
       (uint8_t*)(hMessage).c_str(),
        hMessage.size()
      );
      NS_ASSERT(packet);

      NS_LOG_FUNCTION(this << "Sending Response to ETSI_QKD_014_GET_KEY\n PacketID: " << packet->GetUid() << " of size: " << packet->GetSize() << hMessage  );
      SendToSocketPair(socket, packet);

  } else if(requestType == ETSI_QKD_004_OPEN_CONNECT) {

      //m_queueLogic->Enqueue(headerIn);
      //HTTPMessage h2 = m_queueLogic->Dequeue();

      ProcessOpenConnectRequest(headerIn, socket);


  } else if(requestType == ETSI_QKD_004_GET_KEY) {
      ProcessGetKey004Request(ksid, headerIn, socket); 
  } else if(requestType == ETSI_QKD_004_CLOSE) {
      ProcessCloseRequest(ksid, headerIn, socket);

  } else if(requestType == STORE_KEY) {

    std::string payload = headerIn.GetMessageBodyString(); //Read payload
    nlohmann::json payloadContent;
    try{
      payloadContent = nlohmann::json::parse(payload); //Parse payload to JSON
    }catch(...){
      NS_LOG_FUNCTION( this << "JSON parse error!"); //Catch parse error
    }

    //Read JSON structure
    std::string keyValue, keyId, moduleId, matchingModuleId;
    if(payloadContent.contains("key_ID"))
      keyId = payloadContent["key_ID"]; //Read key ID(Mandatory)
    else{
      NS_LOG_ERROR(this << "QKD-key ID missing!");
      return;
    }
    if(payloadContent.contains("key")) 
    { 
      std::string keyValueBase64 = payloadContent["key"]; //Read key value(Mandatory)
      keyValue = m_encryptor->Base64Decode(keyValueBase64); //Read key value(Mandatory)
    }else{
      NS_LOG_ERROR(this << "QKD-key value missing!");
      return;
    }
    moduleId = payloadContent["qkd_module_ID"]; //Read local QKD module ID(Mandatory)
    matchingModuleId = payloadContent["matching_qkd_module_ID"]; //Read peer QKD module ID(Mandatory)

    NS_LOG_INFO(this << "\nRequest:\t" << "STORE_KEY"
                      << "\nKeyID:\t" << keyId
                      << "\nKeyValue:\t" << keyValue
                      << "\nKeySize(bits):\t" << keyValue.size()*8
                      << "\nQKD Module ID:\t" << moduleId
                      << "\nMatching QKD Module ID:\t" << matchingModuleId);

    /**
      * Currently we will go with the following idea:
      * - KM with a higher Node ID is selected as a master.
      * - Master and slave reformats keys to a default size for THIS connection!
      * - Master and slave KM store keys. Keys are marked as READY.
      *   Key IDs are:
      *     for master: HASH-SHA1(QKD-key ID | QKD module ID | matching QKD module ID | chunk number)
      *     for slave:  HASH-SHA1(QKD-key ID | matching QKD module ID | QKD module ID | chunk number)
      *
      * The verfication procedure is not implemented. It should be similar to a Q3P STORE subprotocol.
      */

    //Determine the destination KM node based on QKD module ID
    auto it = m_qkdmodules.find(moduleId);
    uint32_t dstNodeId;
    if(it!=m_qkdmodules.end())
      dstNodeId = it->second;
    else
      NS_FATAL_ERROR(this << "Unknown module ID");

    //Determine a KM role
    bool isMaster {false};
    if(GetNode()->GetId() > dstNodeId)
      isMaster = true; //This node, with higher node ID, takes role of a master!

   
    Ptr<QBuffer> buffer = GetQBuffer(dstNodeId); //Select QKD buffer
    if(!buffer){
      NS_LOG_ERROR(this << "Buffer not found!");
      return;
    }
    Ptr<QKDEncryptor> encryptor = Create<QKDEncryptor>(64); //64 bits long key IDs. Collisions->0
    uint32_t keySizeInBits = keyValue.size() ? keyValue.size()*8 : 0;
    if(isMaster)
      m_qkdKeyGeneratedTrace(moduleId, keyId, keySizeInBits);
    else
      m_qkdKeyGeneratedTrace(matchingModuleId, keyId, keySizeInBits);
    
    NS_LOG_FUNCTION(this << "keySizeInBytes:" << keyValue.size());

    NS_LOG_FUNCTION(this << "keySizeInBits:" << keySizeInBits);

    std::string hashInput;
    if(isMaster)
      hashInput = keyId + moduleId + matchingModuleId; //HASH input for master
    else
      hashInput = keyId + matchingModuleId + moduleId; //HASH input for slave
    NS_ASSERT(!hashInput.empty());

    uint16_t blockIndex {0};
    uint32_t blockSize {buffer->GetKeySize()/8}; //Current default key size for connection

    NS_LOG_FUNCTION(this << "blockSize:" << blockSize);

    while(!keyValue.empty())
    {
      std::string keyValueTemp {keyValue};
      if(keyValue.size() >= blockSize)
        keyValueTemp = keyValue.substr(0, blockSize); //Take portion of the QKD-key value for KMA-key
      std::string completeHashInput = hashInput + std::to_string(blockIndex); //Complete HASH input
      std::string blockKeyId {encryptor->SHA1(completeHashInput)}; //Generate KMA-key ID based on the HASH output
      Ptr<QKDKey> newKey = Create<QKDKey>(blockKeyId, keyValueTemp); //Create a QKDKey object to represent KMA-key
      newKey->SetModuleId(moduleId);
      buffer->StoreKey(newKey); //Store KMA-key in QKD buffer
      keyValue.erase(0, blockSize); //Update QKD-key value
      blockIndex++;
    }

    UpdateLinkState(dstNodeId); //Update link state on generation for link UP.

    if(isMaster)
      SBufferClientCheck(dstNodeId); //We should check the state of the s-buffers now that there is fresh key material

  }
}

void
QKDKeyManagerSystemApplication::ProcessPacketKMSs(HTTPMessage headerIn, Ptr<Packet> packet, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this);
    if(headerIn.GetUri() != "") //Process request!
        ProcessRequestKMS(headerIn, socket);
    else //Process response!
        ProcessResponseKMS(headerIn, packet, socket);
}


void
QKDKeyManagerSystemApplication::ProcessRequestKMS(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this);
    QKDKeyManagerSystemApplication::RequestType requestType;
    std::string s = headerIn.GetUri();
    std::string delimiter = "/";

    size_t pos = 0;
    std::string token;
    std::vector<std::string> uriParams;
    while((pos = s.find(delimiter)) != std::string::npos){
        token = s.substr(0, pos);
        if(!token.empty()){
            uriParams.push_back(token);
        }
        s.erase(0, pos + delimiter.length());
    }
    if(!s.empty()){
        uriParams.push_back(s);
    }
    requestType = FetchRequestType(uriParams[4]); // new_app, register, fill, transform_keys, close, relay_keys

    if(requestType == NEW_APP)
        ProcessNewAppRequest(headerIn, socket);
    else if(requestType == REGISTER){
        std::string ksid = uriParams[5];
        NS_ASSERT( !ksid.empty() );
        ProcessRegisterRequest(headerIn, ksid, socket);
    }else if(requestType == FILL){
        std::string resource = uriParams[3];
        ProcessFillRequest(headerIn, resource, socket);
    }else if(requestType == TRANSFORM_KEYS){
        ProcessSKeyCreateRequest(headerIn, socket);
    }else if(requestType == ETSI_QKD_004_KMS_CLOSE){
        std::string ksid = uriParams[5];
        NS_ASSERT( !ksid.empty() );
        ProcessKMSCloseRequest(headerIn, socket, ksid);
    }else if(requestType == RELAY_KEYS){
        ProcessRelayRequest(headerIn, socket);
    }
    else if(requestType == RELAY_ASSIST){
        ProcessRelayAssistRequest(headerIn, socket);
    }
    else if(requestType == RELAY_WINNER_RECOMMEND){
    ProcessSourceWinnerRecommendationRequest(headerIn, socket);
    }
    else if(requestType == RELAY_PATH_BORROW){
        ProcessRelayPathBorrowRequest(headerIn, socket);
    }
    else if(requestType == RELAY_PATH_BORROW_ACK){
        ProcessRelayPathBorrowAckRequest(headerIn, socket);
    }
    else if(requestType == RELAY_PATH_PROBE){
        ProcessRelayPathProbeRequest(headerIn, socket);
    }
    else if(requestType == RELAY_PATH_PROBE_ACK){
        ProcessRelayPathProbeAckRequest(headerIn, socket);
    }
    else
        NS_FATAL_ERROR( this << "Invalid request made to this KMS!" );
}

void
QKDKeyManagerSystemApplication::ProcessResponseKMS(HTTPMessage headerIn, Ptr<Packet> packet, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION( this << "Processing peer KMS response" << headerIn.GetRequestUri());

  if(headerIn.GetRequestUri() != ""){
    std::vector<std::string> uriParams = ReadUri(headerIn.GetRequestUri());
    NS_LOG_FUNCTION(this << uriParams[4]);
    RequestType methodType = FetchRequestType(uriParams[4]);

    if(methodType == NEW_APP)
        ProcessNewAppResponse(headerIn, socket);
    else if(methodType == REGISTER)
        ProcessRegisterResponse(headerIn, socket);
    else if(methodType == FILL)
        ProcessFillResponse(headerIn, Ipv4Address(uriParams[0].c_str()));
    else if(methodType == TRANSFORM_KEYS)
        ProcessSKeyCreateResponse(headerIn, socket);
    else if(methodType == ETSI_QKD_004_KMS_CLOSE)
        ProcessKMSCloseResponse(headerIn, socket);
    else if(methodType == RELAY_KEYS)
        ProcessRelayResponse(headerIn);
    else if(methodType == RELAY_ASSIST){
      ProcessRelayAssistResponse(headerIn, GetDestinationKmsAddress(socket));
    }
    else if(methodType == RELAY_WINNER_RECOMMEND){
      // V1: fire-and-forget control message, no response-side action needed.
      if (m_enableSourceWinnerDebugLog)
      {
        NS_LOG_UNCOND("[SRC-WINNER-RESP] kms=" << GetNode()->GetId()
                      << " action=ignore");
      }

      HttpKMSCompleteQuery(GetDestinationKmsAddress(socket));
    }
    else if(methodType == RELAY_PATH_BORROW){
      NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-RESP] kms=" << GetNode()->GetId()
                    << " status=" << uint32_t(headerIn.GetStatus()));

      HttpKMSCompleteQuery(GetDestinationKmsAddress(socket));
    }
    else if(methodType == RELAY_PATH_BORROW_ACK){
      NS_LOG_UNCOND("[A20-PATH-BORROW-ACK-RESP] kms=" << GetNode()->GetId()
                    << " status=" << uint32_t(headerIn.GetStatus()));

      HttpKMSCompleteQuery(GetDestinationKmsAddress(socket));
    }
    else if(methodType == RELAY_PATH_PROBE){
      NS_LOG_UNCOND("[A20-PROBE-REQ-RESP] kms=" << GetNode()->GetId()
                    << " status=" << uint32_t(headerIn.GetStatus()));

      HttpKMSCompleteQuery(GetDestinationKmsAddress(socket));
    }
    else if(methodType == RELAY_PATH_PROBE_ACK){
      NS_LOG_UNCOND("[A20-PROBE-ACK-RESP] kms=" << GetNode()->GetId()
                    << " status=" << uint32_t(headerIn.GetStatus()));

      HttpKMSCompleteQuery(GetDestinationKmsAddress(socket));
    }
    else
      NS_FATAL_ERROR( this << "Invalid request method!" );
  }

}


/**
 * ********************************************************************************************

 *        ETSI004 APP-KMS functions

 * ********************************************************************************************
 */

void
QKDKeyManagerSystemApplication::ProcessOpenConnectRequest(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << headerIn.GetMessageBodyString());
    std::string payload = headerIn.GetMessageBodyString();
    nlohmann::json jOpenConnectRequest;
    try{
        jOpenConnectRequest = nlohmann::json::parse(payload);
    }catch(...) {
        NS_FATAL_ERROR( this << "JSON parse error!" );
    }

    std::string ksid;
    std::string srcSaeId;
    std::string dstSaeId;
    QKDKeyManagerSystemApplication::QoS inQos;
    if(jOpenConnectRequest.contains("Destination"))
        dstSaeId = jOpenConnectRequest["Destination"];
    if(jOpenConnectRequest.contains("Source"))
        srcSaeId = jOpenConnectRequest["Source"];
    if(jOpenConnectRequest.contains("Key_stream_ID"))
        ksid = jOpenConnectRequest["Key_stream_ID"];
    ReadJsonQos(inQos, jOpenConnectRequest);
    NS_ASSERT(!srcSaeId.empty() || !dstSaeId.empty());
 

    QKDLocationRegisterEntry conn = GetController()->GetRoute(dstSaeId);
    bool callByMaster {ksid.empty()};
    if(callByMaster){ //Request made by master SAE!
        ksid = CreateKeyStreamSession(srcSaeId, dstSaeId, inQos, ksid); //Create new key stream session!
        if(conn.GetHop() == 1){ //Point-to-point connection
            nlohmann::json jOpenConnectResponse {{"Key_stream_ID", ksid}}; //Key_stream_ID in response!
            HTTPMessage httpMessage;
            httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, jOpenConnectResponse.dump(), {
              {"Content-Type", "application/json; charset=utf-8"},
              {"Request URI", headerIn.GetUri() }
            });
            std::string hMessage = httpMessage.ToString();
            Ptr<Packet> packet = Create<Packet>(
             (uint8_t*)(hMessage).c_str(),
              hMessage.size()
            );
            NS_ASSERT(packet);
            SendToSocketPair(socket, packet); //Respond to SAE!

        }else{ //Not-Supported
            NS_FATAL_ERROR(this << "ETSI QKD 004 is supported only for point-to-point connections");
            return;
        }

        NewAppRequest(ksid); //Send NEW_APP notification

    }else{ //Request made by slave SAE!
      auto it = m_associations004.find(ksid);
      if(it == m_associations004.end()){
          NS_LOG_ERROR(this << "Key stream association identified with " << ksid << "does not exists!");
          //@toDo error response
          return;

      }else if((it->second).srcSaeId != srcSaeId){
          NS_LOG_ERROR(this << "KSID is not registered for this application" <<(it->second).dstSaeId << srcSaeId);
          //@toDo error response
          return;

      }else{
         (it->second).peerRegistered = true; //Change the sate of key stream session to active!
          RegisterRequest(ksid); //Send REGISTER notification
          HTTPMessage httpMessage;
          httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "", {
            {"Content-Type", "application/json; charset=utf-8"},
            {"Request URI", headerIn.GetUri() }
          });
          std::string hMessage = httpMessage.ToString();
          Ptr<Packet> packet = Create<Packet>(
           (uint8_t*)(hMessage).c_str(),
            hMessage.size()
          );
          NS_ASSERT(packet);
          SendToSocketPair(socket, packet); //Respond to SAE!
      }

    }

}

void
QKDKeyManagerSystemApplication::ProcessGetKey004Request(std::string ksid, HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION( this << "Processing get_key request(ETSI 004)" << ksid );
    auto it = m_associations004.find(ksid);
    if(it == m_associations004.end()){
        NS_LOG_DEBUG( this << "Key stream association identified with " << ksid << "does not exists!" );

        //create packet
        HTTPMessage httpMessage;
        httpMessage.CreateResponse(HTTPMessage::HttpStatus::BadRequest, "", {
          {"Request URI", headerIn.GetUri() }
        });
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);

        SendToSocketPair(socket, packet);
        return;
    }
 
    NS_LOG_FUNCTION(this << "EMIRS" << it->second.stre_buffer->GetStreamKeyCount() << it->second.peerRegistered);
    
    if( it->second.peerRegistered && it->second.stre_buffer->GetStreamKeyCount())
    { //Check
        Ptr<QKDKey> keyChunk = it->second.stre_buffer->GetStreamKey();
        if(GetNode()->GetId() > it->second.dstNodeId)
            CheckEtsi004Association(ksid); //Check if new keys need to be negotiated

        nlohmann::json jresponse {
          {"index", std::stoi(keyChunk->GetId())},
          {"Key_buffer", keyChunk->GetKeyString()}
        };
        //No Metadata
        std::string msg = jresponse.dump();

        //create packet
        HTTPMessage httpMessage;
        httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, msg, {
          {"Content-Type", "application/json; charset=utf-8"},
          {"Request URI", headerIn.GetUri() }
        });
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);
        SendToSocketPair(socket, packet);

        m_keyServedTrace(it->second.srcSaeId, keyChunk->GetId(), keyChunk->GetSizeInBits()); //trace served key material etsi 004
        m_keyConsumedLink( //Is always p2p link now for 004
          it->second.srcNodeId, //Source
          it->second.dstNodeId, //Destination
          //{ksid + keyChunk->GetId()},  //Key ID should be combination of ksid+index!
          keyChunk->GetSizeInBits() //Size of key
        );

    }else{
        //Respond with an error. Currently this is the only error on GetKey004, therefore no message is included. @toDo
        NS_LOG_FUNCTION(this << "No keys available in the association buffer. Responding on the request ...");

        auto itSchedule = m_scheduledChecks.find(ksid);
        if(itSchedule!=m_scheduledChecks.end())
        {
          NS_LOG_FUNCTION(this << "The CheckEtsi004Association for ksid ("<< ksid << ") is already scheduled!");
        }else{
          CheckEtsi004Association(ksid);
        }

        //create packet
        HTTPMessage httpMessage;
        httpMessage.CreateResponse(HTTPMessage::HttpStatus::BadRequest, "", {
          {"Request URI", headerIn.GetUri() }
        });
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);

        SendToSocketPair(socket, packet);
    }

}

void
QKDKeyManagerSystemApplication::ProcessCloseRequest(std::string ksid, HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION( this << "Processing CLOSE request ... " << ksid );
    auto it = m_associations004.find(ksid);
    if(it == m_associations004.end()){
      NS_LOG_DEBUG( this << "Key stream association identified with " << ksid << "does not exists!" );
      return;
    }

    HttpQuery query;
    query.method_type = ETSI_QKD_004_KMS_CLOSE; //Close made to peer KMS
    query.ksid = ksid; //Remember ksid
    if(it->second.stre_buffer->GetStreamKeyCount()){
        query.surplus_key_ID = GenerateUUID(); //Generate keyId to empty key stream association
        query.sync_index = it->second.stre_buffer->GetNextIndex(); //Take the first index in the buffer!
    }

    NS_LOG_FUNCTION( this << "Releasing key stream association buffer. Synchronizing with peer KMS ..." );
    CheckSocketsKMS((it->second).dstKmsAddr ); //Check connection to peer KMS!
    Ptr<Socket> sendSocket = GetSendSocketKMS((it->second).dstKmsAddr );
    NS_ASSERT(sendSocket);

    nlohmann::json msgBody;
    if(!query.surplus_key_ID.empty()){
        msgBody["surplus_key_ID"] = query.surplus_key_ID;
        msgBody["sync_index"] = query.sync_index;
    }
    std::string msg = msgBody.dump();

    std::string headerUri = "http://" + GetAddressString((it->second).dstKmsAddr); //Uri starts with destination KMS address
    headerUri += "/api/v1/associations/close_kms/" + ksid;

    //Create packet
    HTTPMessage httpMessage;
    httpMessage.CreateRequest(headerUri, "POST", msg);
    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);

    HttpKMSAddQuery((it->second).dstKmsAddr, query); //Save this query made to the peer KMS!

    sendSocket->Send(packet);
    NS_LOG_FUNCTION( this << "Synchronization information for releasing key stream association sent to peer KMS"
                          << packet->GetUid() << packet->GetSize() );

}


Ptr<SBuffer>
QKDKeyManagerSystemApplication::CreateRelaySBuffer(uint32_t srcNodeId, uint32_t dstNodeId, std::string description)
{
    NS_LOG_FUNCTION(this << srcNodeId << dstNodeId << description);

    Ptr<SBuffer> sBuffer = GetController()->CreateRSBuffer(dstNodeId); //QKDNController Create new S-Buffer
    sBuffer->SetType(SBuffer::Type::RELAY_SBUFFER); 
    sBuffer->Initialize();  
    sBuffer->SetDescription (description); 
    sBuffer->SetIndex( m_qbuffersVector.size() ); 
    
    m_qbuffersVector.push_back(sBuffer);
    m_qbuffers.insert(std::make_pair(dstNodeId, sBuffer) );

    Ptr<QKDKeyManagerSystemApplication> kms;
    uint32_t applicationIndex = 0;
    for(uint32_t i = 0; i < GetNode()->GetNApplications(); ++i)
    {
        kms = GetNode()->GetApplication(i)->GetObject <QKDKeyManagerSystemApplication>();
        applicationIndex = i;
        if(kms) break;
    }
    sBuffer->SetSrcKMSApplicationIndex(applicationIndex);

    //CREATE QKD GRAPH
    QKDGraphManager *QKDGraphManager = QKDGraphManager::getInstance();    
    std::string graphTitle = "SBUFFER (RELAY): " +  std::to_string(srcNodeId) + " - " + std::to_string(dstNodeId); 
    Ptr<Node> dstNode = NodeList::GetNode(dstNodeId); 
    QKDGraphManager->CreateGraphForBuffer(
      GetNode(), 
      dstNode,
      sBuffer->GetIndex(), 
      sBuffer->GetSrcKMSApplicationIndex(), 
      graphTitle, 
      "png",
      sBuffer
    );

    
    return sBuffer;
}

/**
 * ********************************************************************************************

 *        KMS-KMS functions

 * ********************************************************************************************
 */

void
QKDKeyManagerSystemApplication::ProcessRelayRequest(HTTPMessage headerIn, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this << headerIn.GetUri());
  std::vector<std::string> uriParams {ReadUri(headerIn.GetUri())};
  std::string reqId = uriParams[6];
  NS_LOG_FUNCTION(this << reqId);

  std::string payload = headerIn.GetMessageBodyString();
  nlohmann::json jRelayPayload;
  try{
    jRelayPayload = nlohmann::json::parse(payload);
  }catch(...){
    NS_FATAL_ERROR( this << "JSON parse error!" );
  }

  /*uint32_t srcNodeId {0}, dstNodeId {0};

  uint32_t relayFlowId = 0;
  uint64_t relayUrgencyBits = 0ull;

  if(jRelayPayload.contains("source_node_id"))
    srcNodeId = jRelayPayload["source_node_id"];

  if (jRelayPayload.contains("relay_flow_id"))
    relayFlowId = jRelayPayload["relay_flow_id"];
  else
    relayFlowId = dstNodeId;

  if (jRelayPayload.contains("relay_debt_bits"))
    relayUrgencyBits = jRelayPayload["relay_debt_bits"];
  
  if(jRelayPayload.contains("destination_node_id"))
    dstNodeId = jRelayPayload["destination_node_id"];*/

  uint32_t srcNodeId {0}, dstNodeId {0};

  uint32_t relayFlowId = 0;
  uint32_t propagatedWinnerDst = 0;
  uint64_t relayUrgencyBits = 0ull;

  if (jRelayPayload.contains("source_node_id"))
    srcNodeId = jRelayPayload["source_node_id"];

  if (jRelayPayload.contains("destination_node_id"))
    dstNodeId = jRelayPayload["destination_node_id"];

  if (jRelayPayload.contains("relay_flow_id"))
    relayFlowId = jRelayPayload["relay_flow_id"];
  else
    relayFlowId = dstNodeId;

  if (jRelayPayload.contains("relay_selected_winner_dst"))
    propagatedWinnerDst = jRelayPayload["relay_selected_winner_dst"];

  if (jRelayPayload.contains("relay_debt_bits"))
    relayUrgencyBits = jRelayPayload["relay_debt_bits"];

  /*NS_ASSERT(srcNodeId && dstNodeId);
  NS_LOG_FUNCTION(this << srcNodeId << GetNode()->GetId() << dstNodeId);

  bool terminateRelay {false};
  std::vector<std::string> keyIds {}, keys {};*/

  NS_ASSERT(srcNodeId && dstNodeId);
  NS_LOG_FUNCTION(this << srcNodeId << GetNode()->GetId() << dstNodeId);

  // A9.2: relayUrgencyBits now carries path-local feeder shortfall,
  // not local debt / relay-buffer deficit.
  bool terminateRelay {false};
  std::vector<std::string> keyIds {}, keys {};


  if(!jRelayPayload.contains("repeater_node_id"))
  { 
    NS_LOG_FUNCTION(this << "Is this first node in path?");
    Ptr<SBuffer> sBuffer = GetSBuffer(srcNodeId, "dec"); //Get decryption buffer!
    NS_ASSERT(sBuffer);
    std::string keyId;
    for(nlohmann::json::iterator it = jRelayPayload["keys"].begin(); it != jRelayPayload["keys"].end(); ++it)
    {
      //Ptr<QKDKey> key = sBuffer->QBuffer::GetKey((it.value())["key_ID"] );
      keyId = (it.value())["key_ID"];
      Ptr<QKDKey> key = sBuffer->GetKey(keyId);
      //First error: no keys to relay on first hop(not normal case)
      if(!key){
        NS_LOG_FUNCTION(this << "Relay key with ID" <<(it.value())["key_ID"] << "not found! Relay is terminated!");
        terminateRelay = true;
        continue;
        //continue to spent same key material(easy version)
        //(harder: first hop can move keys back to S-Buffer, and same will be done at source!)
      }
      NS_LOG_FUNCTION(this << "\nFirstNode -> Relay key -> ID: " << key->GetId()
                           << "\nFirstNode -> Relay key -> key: " << key->GetKeyString());
      keyIds.push_back(key->GetId());
      keys.push_back(key->GetKeyString());
    }

    if(GetNode()->GetId() > srcNodeId)//this is master KMS
      SBufferClientCheck(srcNodeId); //run sbuffer client check for LOCAL Sbuffer

  }else{ //Read {KeyId, eKey, eKeyId}, decrypt eKey!

    NS_LOG_FUNCTION(this << "Read {KeyId, eKey, eKeyId}, decrypt eKey!");

    uint32_t previousNodeId = jRelayPayload["repeater_node_id"];
    std::vector<std::string> ekeys {}, ekeyIds {};
    Ptr<SBuffer> decBuffer = GetSBuffer(previousNodeId, "dec");
    NS_ASSERT(decBuffer);
    Ptr<QKDEncryptor> decryptor = CreateObject<QKDEncryptor>();
    std::string keyId;
    for(nlohmann::json::iterator it = jRelayPayload["keys"].begin(); it != jRelayPayload["keys"].end(); ++it)
    {
      ekeys.push_back((it.value())["ekey"] );
      ekeyIds.push_back((it.value())["ekey_ID"] );
      keyIds.push_back((it.value())["key_ID"] );
      //Get ekey_ID
      //Ptr<QKDKey> key = decBuffer->QBuffer::GetKey((it.value())["ekey_ID"] );
      keyId = (it.value())["ekey_ID"];
      Ptr<QKDKey> key = decBuffer->GetKey(keyId);
      if(!key){
        //Second error: no keys to decrypt relay keys(not normal case)
        NS_LOG_FUNCTION(this << "Decryption key with ID" <<(it.value())["ekey_ID"] << "is not found! Relay is terminated!");
        terminateRelay = true;
      }
      keys.push_back( decryptor->COTP(key->GetKeyString(),(it.value())["ekey"]) );
    }

    if(GetNode()->GetId() > previousNodeId) //this is master KMS
      SBufferClientCheck(previousNodeId); //run sbuffer client check for LOCAL Sbuffer
  }

  //If it is relay node encrypt keys to next Hop
  if(GetNode()->GetId() != dstNodeId && !terminateRelay)
  {
    NS_LOG_FUNCTION(this << "Forwarding relay");
    QKDLocationRegisterEntry conn = GetController()->GetRoute(dstNodeId);
    Ptr<SBuffer> encBuffer = GetSBuffer(conn.GetNextHop(), "enc");
    NS_ASSERT(encBuffer);

    const uint32_t encDefaultKeySize = encBuffer->GetKeySize();
    const uint32_t relayRequestedBits = keyIds.size() * encDefaultKeySize;
    const uint32_t feederBitsNow =
        encBuffer->GetDefaultKeyCount() * encDefaultKeySize;

    const uint64_t hopPathShortfallBits =
        (relayRequestedBits > feederBitsNow)
            ? uint64_t(relayRequestedBits - feederBitsNow)
            : 0ull;

    const uint64_t mergedRequestUrgencyBits =
        std::max<uint64_t>(relayUrgencyBits, hopPathShortfallBits);

    NS_LOG_UNCOND("[URG-HOP-SHORTFALL] kms=" << GetNode()->GetId()
      << " relayFlowId=" << relayFlowId
      << " nextHop=" << conn.GetNextHop()
      << " requestedBits=" << relayRequestedBits
      << " feederBitsNow=" << feederBitsNow
      << " hopShortfallBits=" << hopPathShortfallBits
      << " inUrg=" << relayUrgencyBits
      << " outUrg=" << mergedRequestUrgencyBits);

    const uint32_t requestedKeysCount =
        static_cast<uint32_t>(keyIds.size());

    uint32_t availableKeysCount =
        encBuffer->GetDefaultKeyCount(requestedKeysCount);

    // Third error: no keys to forward relay on this feeder LOCAL_SBUFFER(nextHop, enc).
    // For fixed far-flow A16, do not fail immediately. First try to arm feeder rescue
    // on the current shared hop, then return BadRequest so the upstream side can retry.
    NS_LOG_FUNCTION(this << "zzz:" << availableKeysCount << requestedKeysCount);

    if (availableKeysCount != requestedKeysCount)
    {
      const uint32_t nextHop = conn.GetNextHop();

      const uint32_t protectedWinnerDst =
          GetProtectedRelayWinnerForNextHop(nextHop);

      const uint32_t arbitrationWinnerDst =
          GetRelayArbitrationWinnerForNextHop(nextHop);

      // A18 path propagation:
      // downstream KMS may not have local RELAY_SBUFFER contender state,
      // so use winner propagated from upstream relay request when local arbitration is empty.
      const uint32_t effectiveWinnerDst =
          (protectedWinnerDst != 0)
              ? protectedWinnerDst
              : ((arbitrationWinnerDst != 0)
                    ? arbitrationWinnerDst
                    : propagatedWinnerDst);

      const bool isFeederWinnerRelay =
          (effectiveWinnerDst != 0) &&
          (relayFlowId == effectiveWinnerDst);

      Ptr<QBuffer> feederQBuffer = GetQBuffer(nextHop);
      NS_ASSERT(feederQBuffer);

      const uint32_t qLevelBefore = feederQBuffer->GetBitCount();
      const uint32_t qThrBits     = feederQBuffer->GetMthr();

      const bool feederPrimaryOwner =
          (GetNode()->GetId() > nextHop);

      const uint32_t missingKeysCount =
          (requestedKeysCount > availableKeysCount)
              ? (requestedKeysCount - availableKeysCount)
              : 0u;

      uint32_t rescueBits = missingKeysCount * encDefaultKeySize;

      const uint32_t reserveBits =
          GetFixedWinnerFeederReserveBits(encDefaultKeySize);

      if (rescueBits < reserveBits)
      {
        rescueBits = reserveBits;
      }

      rescueBits -= (rescueBits % encDefaultKeySize);
      if (rescueBits == 0)
      {
        rescueBits = encDefaultKeySize;
      }

      bool rescueAttempted = false;
      const char* rescueMode = "none";

      if (isFeederWinnerRelay)
      {
        if (!feederPrimaryOwner)
        {
          bool ownerAssistPending = false;
          auto ap = m_relayOwnerAssistPendingByNextHop.find(nextHop);
          if (ap != m_relayOwnerAssistPendingByNextHop.end())
          {
            ownerAssistPending = ap->second.armed;
          }

          bool localFillPending = false;
          auto lf = m_relayLocalFillPendingByNextHop.find(nextHop);
          if (lf != m_relayLocalFillPendingByNextHop.end())
          {
            localFillPending = lf->second;
          }

          const bool pulseEpisodeAvailable =
              !m_relayPulseSpentByNextHop[nextHop];

          bool pulseCooldownOk = true;
          auto lp = m_lastRelayPulseSecByNextHop.find(nextHop);
          if (lp != m_lastRelayPulseSecByNextHop.end())
          {
            const double ageSec =
                Simulator::Now().GetSeconds() - lp->second;

            if (ageSec < m_relayFeederBorrowCooldownSec)
            {
              pulseCooldownOk = false;
            }
          }

          bool a20PathGateOk = true;

          if (m_enableRelayPathTargetPropagation)
          {
            a20PathGateOk = false;

            auto txIt = m_relayPathTxnByDst.find(relayFlowId);
            if (txIt != m_relayPathTxnByDst.end())
            {
              const double nowSec = Simulator::Now().GetSeconds();
              const RelayPathTxnState& tx = txIt->second;

              a20PathGateOk =
                  tx.active &&
                  tx.waitingAck &&
                  tx.txId != 0 &&
                  nowSec <= tx.validUntilSec &&
                  tx.downstreamKmNodeId == nextHop;
            }
          }

          if (a20PathGateOk &&
              !ownerAssistPending &&
              !localFillPending &&
              pulseEpisodeAvailable &&
              pulseCooldownOk &&
              rescueBits >= encDefaultKeySize)
          {
            auto& pending = m_relayOwnerAssistPendingByNextHop[nextHop];
            pending.armed = true;
            pending.preposition = false;
            pending.relayDstKmNodeId = relayFlowId;
            pending.requestedBits = rescueBits;
            pending.grantedBits = 0;

            NS_LOG_UNCOND("[A16-FWD-OWNER-ASSIST-ARM] kms=" << GetNode()->GetId()
                          << " relayFlowId=" << relayFlowId
                          << " nextHop=" << nextHop
                          << " availableKeysCount=" << availableKeysCount
                          << " requestedKeysCount=" << requestedKeysCount
                          << " missingKeysCount=" << missingKeysCount
                          << " rescueBits=" << rescueBits
                          << " qLevelBefore=" << qLevelBefore
                          << " qThrBits=" << qThrBits
                          << " a20PathGateOk=" << (a20PathGateOk ? 1 : 0));

            SendRelayAssistRequest(nextHop, relayFlowId, rescueBits);
            rescueAttempted = true;
            rescueMode = "owner_assist";
          }
          else
          {
            const char* skipReason = "unknown";

            if (!a20PathGateOk)
            {
              skipReason = "no_active_a20_path_txn_for_next_hop";
            }
            else if (ownerAssistPending)
            {
              skipReason = "assist_pending";
            }
            else if (localFillPending)
            {
              skipReason = "local_fill_pending";
            }
            else if (!pulseEpisodeAvailable)
            {
              skipReason = "episode_spent";
            }
            else if (!pulseCooldownOk)
            {
              skipReason = "pulse_cooldown";
            }
            else if (rescueBits < encDefaultKeySize)
            {
              skipReason = "rescue_bits_zero";
            }

            NS_LOG_UNCOND("[A16-FWD-OWNER-ASSIST-SKIP] kms=" << GetNode()->GetId()
                          << " relayFlowId=" << relayFlowId
                          << " nextHop=" << nextHop
                          << " reason=" << skipReason
                          << " availableKeysCount=" << availableKeysCount
                          << " requestedKeysCount=" << requestedKeysCount
                          << " missingKeysCount=" << missingKeysCount
                          << " rescueBits=" << rescueBits
                          << " qLevelBefore=" << qLevelBefore
                          << " qThrBits=" << qThrBits
                          << " a20PathGateOk=" << (a20PathGateOk ? 1 : 0));
          }
        }
        else
        {
          bool localFillPending = false;
          auto lf = m_relayLocalFillPendingByNextHop.find(nextHop);
          if (lf != m_relayLocalFillPendingByNextHop.end())
          {
            localFillPending = lf->second;
          }

          if (!localFillPending && rescueBits >= encDefaultKeySize)
          {
            FillResult fr =
                Fill(nextHop,
                     "enc",
                     rescueBits,
                     FillReason::RELAY_FEED);

            NS_LOG_UNCOND("[A16-FWD-PRIMARY-RELAY-FEED] kms=" << GetNode()->GetId()
                          << " relayFlowId=" << relayFlowId
                          << " nextHop=" << nextHop
                          << " availableKeysCount=" << availableKeysCount
                          << " requestedKeysCount=" << requestedKeysCount
                          << " missingKeysCount=" << missingKeysCount
                          << " rescueBits=" << rescueBits
                          << " grantedBits=" << fr.grantedBits
                          << " qLevelBefore=" << qLevelBefore
                          << " qLevelAfter=" << feederQBuffer->GetBitCount()
                          << " qThrBits=" << qThrBits);

            rescueAttempted = (fr.grantedBits > 0);
            rescueMode = "primary_relay_feed";
          }
          else
          {
            NS_LOG_UNCOND("[A16-FWD-PRIMARY-RELAY-FEED-SKIP] kms=" << GetNode()->GetId()
                          << " relayFlowId=" << relayFlowId
                          << " nextHop=" << nextHop
                          << " reason="
                          << (localFillPending ? "local_fill_pending" : "rescue_bits_zero")
                          << " availableKeysCount=" << availableKeysCount
                          << " requestedKeysCount=" << requestedKeysCount
                          << " missingKeysCount=" << missingKeysCount
                          << " rescueBits=" << rescueBits
                          << " qLevelBefore=" << qLevelBefore
                          << " qThrBits=" << qThrBits);
          }
        }
      }
      else
      {
        NS_LOG_UNCOND("[A18-FWD-RESCUE-NOT-ELIGIBLE] kms=" << GetNode()->GetId()
                      << " relayFlowId=" << relayFlowId
                      << " nextHop=" << nextHop
                      << " protectedWinnerDst=" << protectedWinnerDst
                      << " arbitrationWinnerDst=" << arbitrationWinnerDst
                      << " propagatedWinnerDst=" << propagatedWinnerDst
                      << " effectiveWinnerDst=" << effectiveWinnerDst
                      << " availableKeysCount=" << availableKeysCount
                      << " requestedKeysCount=" << requestedKeysCount
                      << " missingKeysCount=" << missingKeysCount
                      << " qLevelBefore=" << qLevelBefore
                      << " qThrBits=" << qThrBits);
      }

      terminateRelay = true;

      uint32_t previousNodeId;
      if (jRelayPayload.contains("repeater_node_id"))
      {
        previousNodeId = jRelayPayload["repeater_node_id"];
      }
      else
      {
        previousNodeId = jRelayPayload["source_node_id"];
      }

      NS_LOG_UNCOND("[A18-FWD-FAIL] kms=" << GetNode()->GetId()
                    << " relayFlowId=" << relayFlowId
                    << " nextHop=" << nextHop
                    << " availableKeysCount=" << availableKeysCount
                    << " requestedKeysCount=" << requestedKeysCount
                    << " missingKeysCount=" << missingKeysCount
                    << " rescueAttempted=" << (rescueAttempted ? 1 : 0)
                    << " rescueMode=" << rescueMode
                    << " protectedWinnerDst=" << protectedWinnerDst
                    << " arbitrationWinnerDst=" << arbitrationWinnerDst
                    << " propagatedWinnerDst=" << propagatedWinnerDst
                    << " effectiveWinnerDst=" << effectiveWinnerDst
                    << " qLevelBefore=" << qLevelBefore
                    << " qThrBits=" << qThrBits);

      const uint64_t mergedUrgencyBits = mergedRequestUrgencyBits;

      NS_LOG_UNCOND("[URG-FAIL-RESP] kms=" << GetNode()->GetId()
        << " relayFlowId=" << relayFlowId
        << " nextHop=" << nextHop
        << " requestedBits=" << relayRequestedBits
        << " feederBitsNow=" << feederBitsNow
        << " hopShortfallBits=" << hopPathShortfallBits
        << " outUrg=" << mergedUrgencyBits);

      nlohmann::json jrelayResponse{
        {"node-id", GetNode()->GetId()},
        {"relay_flow_id", relayFlowId},
        {"relay_urgency_bits", mergedUrgencyBits}
      };

      std::string msg = jrelayResponse.dump();

      HTTPMessage httpMessage;
      httpMessage.CreateResponse(HTTPMessage::HttpStatus::BadRequest, msg, {
        {"Request URI", headerIn.GetUri() }
      });

      std::string hMessage = httpMessage.ToString();
      Ptr<Packet> packet = Create<Packet>(
       (uint8_t*)(hMessage).c_str(),
        hMessage.size()
      );
      NS_ASSERT(packet);

      NS_LOG_FUNCTION(this << "Sending response"
                           << packet->GetUid()
                           << packet->GetSize());

      Ipv4Address peerAddress = GetPeerKmAddress(previousNodeId);
      Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
      sendSocket->Send(packet);

      return;
    }

    Ptr<QKDEncryptor> encryptor = CreateObject<QKDEncryptor>(); //Get Encryptor to relay keys to destination
    NS_ASSERT(encryptor);

    nlohmann::json jRelay;

    //uint32_t encDefaultKeySize = encBuffer->GetKeySize();
    for(uint32_t i = 0; i < keyIds.size(); i++)
    {
      NS_LOG_FUNCTION(this << i << keyIds.size() << encDefaultKeySize);
      Ptr<QKDKey> encKey = encBuffer->GetKey(encDefaultKeySize); //Get key with default key size!
      if(encKey){
        NS_LOG_FUNCTION(this << "\nMiddleNode -> Relay key -> eKeyId" << encKey->GetId()
                             << "\nMiddleNode -> Relay key -> keyId" << keyIds[i]);
        std::string encryptedKey = encryptor->COTP(encKey->GetKeyString(), keys[i]); //key, input
        NS_LOG_FUNCTION(this << "\nMiddleNode -> Relay key -> ekey" << encryptedKey);
        jRelay["keys"].push_back({ {"key_ID", keyIds[i]}, {"ekey_ID", encKey->GetId()}, {"ekey", encryptedKey} });
        m_keyConsumedRelay(
          GetNode()->GetId(),
          GetNode()->GetId(),
          conn.GetNextHop(),
          encKey->GetSizeInBits()
        );
      }
    }
    if(GetNode()->GetId() > conn.GetNextHop()) //this is master KMS
      SBufferClientCheck(conn.GetNextHop()); //run sbuffer client check for LOCAL Sbuffer
    //jRelay["source_node_id"] = srcNodeId;
    //jRelay["destination_node_id"] = dstNodeId;
    //jRelay["repeater_node_id"] = GetNode()->GetId();

    jRelay["source_node_id"] = srcNodeId;
    jRelay["destination_node_id"] = dstNodeId;
    jRelay["repeater_node_id"] = GetNode()->GetId();
    jRelay["relay_flow_id"] = relayFlowId;
    jRelay["relay_debt_bits"] = mergedRequestUrgencyBits;

    if (jRelayPayload.contains("relay_selected_winner_dst"))
    {
      jRelay["relay_selected_winner_dst"] =
          jRelayPayload["relay_selected_winner_dst"];
    }

    //m_keyConsumedRelay( GetNode()->GetId(), GetNode()->GetId(), conn.GetNextHop(), keyIds.size()*encBuffer->GetKeySize() );

    Ipv4Address nextHopAddress = GetPeerKmAddress(conn.GetNextHop());
    std::string headerUri = "http://" + GetAddressString(nextHopAddress);
    headerUri += "/api/v1/keys/relay/?req_id=/" + reqId;
    std::string msg = jRelay.dump();

    //Create packet
    HTTPMessage httpMessage;
    httpMessage.CreateRequest(headerUri, "POST", msg);
    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);

    CheckSocketsKMS( nextHopAddress ); //Check connection to peer KMS!
    Ptr<Socket> sendSocket = GetSendSocketKMS( nextHopAddress );

    HttpQuery query;
    query.method_type = RELAY_KEYS; //Relay
    query.req_id = reqId;
    query.peerNodeId = conn.GetNextHop(); //Peer -- next hop
    if(jRelayPayload.contains("repeater_node_id"))
      query.prev_hop_id = jRelayPayload["repeater_node_id"];
    else
      query.prev_hop_id = srcNodeId;
    query.request_uri = headerIn.GetUri();
    HttpProxyRequestAdd(query);

    sendSocket->Send(packet);
    NS_LOG_FUNCTION(this << "Packet sent" << conn.GetNextHop()
                          << packet->GetUid() << packet->GetSize());

  }else if(!terminateRelay)
  {
    //Destination reached
    NS_LOG_FUNCTION(this << "Destination reached!");
    NS_LOG_FUNCTION(this << "srcNodeId:" << srcNodeId);
    Ptr<SBuffer> sBuffer = GetSBuffer(srcNodeId, "dec");
    if(!sBuffer)
    { 
      NS_LOG_FUNCTION(this << "The S-Buffer does not exists! This is new virtual connection!"); 
      uint32_t dstNodeId = GetNode()->GetId();
      sBuffer = CreateRelaySBuffer(dstNodeId, srcNodeId, "(RELAY)");
      m_keys_enc.insert(std::make_pair(srcNodeId, sBuffer)); //Store a pointer to new sBuffer
      m_keys_dec.insert(std::make_pair(srcNodeId, sBuffer)); //Store a pointer to new sBuffer 
    }
    NS_ASSERT(sBuffer);
    NS_LOG_FUNCTION(this << keyIds.size() << keys.size());
    for(uint32_t i = 0; i < keyIds.size(); i++){ //Add keys to RELAY_SBUFFER -- "dec"
      Ptr<QKDKey> key = CreateObject<QKDKey>(keyIds[i], keys[i]);
      NS_LOG_FUNCTION(this << "relay key added" << keyIds[i]);
      sBuffer->StoreKey(key, true);
    }
    //@toDo Response to prev_hop

    /*
    //create packet
    HTTPMessage httpMessage;
    httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "", {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri() }
    });*/

    /*nlohmann::json jrelayResponse{
      {"relay_flow_id", relayFlowId},
      {"relay_urgency_bits", mergedUrgencyBits}
    };

    const std::string responseBody = jrelayResponse.dump();*/
    const uint64_t mergedUrgencyBits = relayUrgencyBits;

    NS_LOG_UNCOND("[URG-SUCCESS-RESP] kms=" << GetNode()->GetId()
      << " relayFlowId=" << relayFlowId
      << " inUrg=" << relayUrgencyBits
      << " outUrg=" << mergedUrgencyBits);

    nlohmann::json jrelayResponse{
      {"relay_flow_id", relayFlowId},
      {"relay_urgency_bits", mergedUrgencyBits}
    };

    const std::string responseBody = jrelayResponse.dump();

    //create packet
    HTTPMessage httpMessage;
    httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, responseBody, {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri() }
    });

    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);

    uint32_t previousNodeId = jRelayPayload["repeater_node_id"]; //It has this field for sure!!!
    Ipv4Address peerAddress = GetPeerKmAddress(previousNodeId);

    NS_LOG_FUNCTION( this 
      << "Sending response" 
      << headerIn.GetUri()
      << packet->GetUid() 
      << packet->GetSize() 
      << "previousNodeId:" 
      << previousNodeId 
      << "peerAddress:" 
      << peerAddress 
      << hMessage
    );

    //Ipv4Address peerAddress = GetController()->GetRoute(previousNodeId).GetNextHopAddress();
    Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
    NS_ASSERT(sendSocket);
    uint32_t outcome = sendSocket->Send(packet);
    NS_LOG_INFO(this << "outcome of sending packet:" << outcome);

  }

}

void
QKDKeyManagerSystemApplication::ProcessRelayResponse(HTTPMessage headerIn)
{

  std::vector<std::string> uriParams = ReadUri(headerIn.GetRequestUri());
  std::string payload = headerIn.GetMessageBodyString();
  std::string reqId = uriParams[6];

  ///
    uint32_t relayFlowId = 0;
  uint64_t relayUrgencyBits = 0ull;

  /*if (!payload.empty())
  {
    try
    {
      nlohmann::json jResp = nlohmann::json::parse(payload);

      if (jResp.contains("relay_flow_id"))
      {
        relayFlowId = jResp["relay_flow_id"];
      }

      if (jResp.contains("relay_urgency_bits"))
      {
        relayUrgencyBits = jResp["relay_urgency_bits"];
      }

      if (m_enableRelayUrgencyExchange && relayFlowId != 0)
      {
        UpdateRemoteRelayUrgency(relayFlowId, relayUrgencyBits);
      }
    }
    catch (...)
    {
      // ignore non-JSON relay responses
    }
  }*/
  
  if (!payload.empty())
  {
    try
    {
      nlohmann::json jResp = nlohmann::json::parse(payload);

      if (jResp.contains("relay_flow_id"))
      {
        relayFlowId = jResp["relay_flow_id"];
      }

      if (jResp.contains("relay_urgency_bits"))
      {
        relayUrgencyBits = jResp["relay_urgency_bits"];
      }

      NS_LOG_UNCOND("[URG-RESP-PARSE] kms=" << GetNode()->GetId()
        << " relayFlowId=" << relayFlowId
        << " relayUrgencyBits=" << relayUrgencyBits
        << " payload=" << payload);

      if (m_enableRelayUrgencyExchange && relayFlowId != 0)
      {
        UpdateRemoteRelayUrgency(relayFlowId, relayUrgencyBits);
      }
    }
    catch (...)
    {
      NS_LOG_UNCOND("[URG-RESP-PARSE-FAIL] kms=" << GetNode()->GetId()
        << " payload=" << payload);
    }
  }
  ////
  Ipv4Address from = uriParams[0].c_str();
  NS_LOG_FUNCTION(this << reqId << from);

  HttpQuery sQuery = GetProxyQuery(reqId); //Find query!
  uint32_t prevHop = sQuery.prev_hop_id; //Get previous node

  if(prevHop != GetNode()->GetId()){

    //////
    if (m_enableRelayUrgencyExchange && relayFlowId != 0)
    {
      // A9.2:
      // The path-local shortfall has already been accumulated on the REQUEST path.
      // On the RESPONSE path we only cache/forward it unchanged.
      UpdateRemoteRelayUrgency(relayFlowId, relayUrgencyBits);
    }
    //////

    //create packet
    HTTPMessage httpMessage;
    httpMessage.CreateResponse(headerIn.GetStatus(), payload, {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", sQuery.request_uri }
    });
    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);


    //PrevHopAddress? for now we take it from routing table! if routing is changed it will not work!
    Ipv4Address peerAddress = GetPeerKmAddress(prevHop);
    //Ipv4Address peerAddress = GetController()->GetRoute(prevHop).GetNextHopAddress();
    CheckSocketsKMS(peerAddress);
    Ptr<Socket> sendSocket = GetSendSocketKMS(peerAddress);
    NS_ASSERT(sendSocket);

    NS_LOG_FUNCTION( this << "Forwarding response" << packet->GetUid() << packet->GetSize() );
    sendSocket->Send(packet);

  }else{

    //Response have reached the source
    NS_LOG_FUNCTION(this << "Response have reached the source!" << headerIn.GetStatus());
    Ptr<SBuffer> relayBuffer = GetSBuffer(sQuery.peerNodeId, "enc");
    NS_ASSERT(relayBuffer);
    std::vector<std::string> keyIds = sQuery.keyIds;
    bool fail {headerIn.GetStatus() != HTTPMessage::HttpStatus::Ok};
    for(const auto& keyId : keyIds){
      if(headerIn.GetStatus() == HTTPMessage::HttpStatus::Ok)
        relayBuffer->MarkKey(keyId, QKDKey::READY);
      else{
        /*nlohmann::json jrelayResponse;
        try{
          jrelayResponse = nlohmann::json::parse(payload);
        }catch(...){
          NS_FATAL_ERROR(this << "JSON parse error!");
        }
        uint32_t dstNodeFail;
        if(jrelayResponse.contains("node-id"))
          dstNodeFail = jrelayResponse["node-id"];
        else
          NS_LOG_ERROR(this << "Response is missing mandatory 'node-id' value!");
        m_keyWasteRelay(GetNode()->GetId(), dstNodeFail, relayBuffer->GetKeySize());*/
        relayBuffer->MarkKey(keyId, QKDKey::OBSOLETE);
      }
    }
    relayBuffer->SetRelayState(false);
    NS_LOG_FUNCTION(this << "\nAmount of key material in RELAY s-buffer (READY): " << relayBuffer->GetSBitCount());
    if(fail){
      //SBufferClientCheck(sQuery.peerNodeId);
      NS_LOG_FUNCTION(this << "relay fail");
    }

  }

  RemoveProxyQuery(reqId);
}

void
QKDKeyManagerSystemApplication::NewAppRequest(std::string ksid)
{
    NS_LOG_FUNCTION(this << ksid);
    auto it = m_associations004.find(ksid);
    if(it == m_associations004.end()){
      NS_LOG_DEBUG( this << "Key stream association identified with " << ksid << "does not exists!" );
      return;
    }

    CheckSocketsKMS((it->second).dstKmsAddr ); //Check connection to peer KMS!
    Ptr<Socket> sendSocket = GetSendSocketKMS((it->second).dstKmsAddr );
    NS_ASSERT(sendSocket);

    nlohmann::json msgBody = {
      {"Source",(it->second).srcSaeId},
      {"Destination",(it->second).dstSaeId},
      {"QoS", {
        {"Key_chunk_size",(it->second).qos.chunkSize}
      }},
      {"Key_stream_ID", ksid}
    };
    std::string msg = msgBody.dump();

    std::ostringstream peerkmsAddressTemp;
   (it->second).dstKmsAddr.Print(peerkmsAddressTemp); //IPv4Address to string
    std::string headerUri = "http://" + peerkmsAddressTemp.str(); //Uri starts with destination KMS address
    headerUri += "/api/v1/associations/new_app";

    //Create packet
    HTTPMessage httpMessage;
    httpMessage.CreateRequest(headerUri, "POST", msg);
    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);

    HttpQuery query;
    query.method_type = RequestType::NEW_APP;
    query.source_sae =(it->second).srcSaeId;
    query.destination_sae =(it->second).dstSaeId;
    query.ksid = ksid;
    HttpKMSAddQuery((it->second).dstKmsAddr, query);

    sendSocket->Send(packet);
    NS_LOG_FUNCTION( this << "NEW_APP: KMS informs peer KMS on new association established!" );
}

void
QKDKeyManagerSystemApplication::ProcessNewAppRequest(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << "Processing NEW_APP request!");
    std::string payload = headerIn.GetMessageBodyString();
    nlohmann::json jNewAppRequest;
    try{
        jNewAppRequest = nlohmann::json::parse(payload);
    }catch(...){
        NS_FATAL_ERROR( this << "JSON parse error!" );
    }

    //uint32_t srcSaeId = -1, dstSaeId = -1;
    std::string srcSaeId, dstSaeId;
    QKDKeyManagerSystemApplication::QoS inQoS;
    std::string ksid;
    if(jNewAppRequest.contains("Destination"))
        dstSaeId = jNewAppRequest["Destination"];
    if(jNewAppRequest.contains("Source"))
        srcSaeId = jNewAppRequest["Source"];
    if(jNewAppRequest.contains("Key_stream_ID"))
        ksid = jNewAppRequest["Key_stream_ID"];
    ReadJsonQos(inQoS, jNewAppRequest);
    NS_ASSERT(!srcSaeId.empty() || !dstSaeId.empty() || !ksid.empty());

    bool qosAgreed {true}; //Check if the QoS can be met! @toDo
    if(qosAgreed){
        CreateKeyStreamSession(dstSaeId, srcSaeId, inQoS, ksid);
        /* Send positive response on the NEW_APP request! In case where
        it is not point-to-point conncetion between the source and the destination
        msg will carry destination_kms address. @toDoR */

        //create packet
        HTTPMessage httpMessage;
        httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "", {
          {"Content-Type", "application/json; charset=utf-8"},
          {"Request URI", headerIn.GetUri() }
        });
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);

        NS_LOG_FUNCTION( this << "NEW_APP request accepted. Association created." );

        auto it = m_associations004.find(ksid);
        if(it == m_associations004.end())
          NS_FATAL_ERROR(this);

        Ipv4Address dstKms =(it->second).dstKmsAddr; //Read destination KMS address from the association entry
        CheckSocketsKMS( dstKms ); //Check connection to dstKms
        Ptr<Socket> sendSocket = GetSendSocketKMS( dstKms ); //Obtain send socket object to reach dstKms
        NS_ASSERT(sendSocket);
        sendSocket->Send(packet);

    }else{
        NS_LOG_ERROR(this << "QoS requirements can not be satisfied");
        return;
    }

}

void
QKDKeyManagerSystemApplication::ProcessNewAppResponse(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION( this << "Processing NEW_APP response" );
    std::vector<std::string> uriParams = ReadUri(headerIn.GetRequestUri());
    Ipv4Address dstKms = uriParams[0].c_str();
    NS_LOG_FUNCTION(this << dstKms);
    auto it = m_httpRequestsQueryKMS.find(dstKms);
    if(it == m_httpRequestsQueryKMS.end() ||(it->second).empty())
        NS_FATAL_ERROR( this << "Response cannot be mapped! HttpQuery empty!" );

    std::string dstSaeId = it->second[0].destination_sae;
    if(headerIn.GetStatus() == 200){ //Status OK
        if(GetController()->GetRoute(dstSaeId).GetHop() == 1) //dstKms for point-to-point scenario!
            HttpKMSCompleteQuery(dstKms); //Point-to-point scenario. Response just as acknowledgement!
        else{//@toDo Trusted relay scenario. QKDApp is waiting for OPEN_CONNECT response!
            bool QoS {true}; //Read QoS from response, calculate its own, and make response!
            if(QoS){
                nlohmann::json jOpenConnectResponse;
                jOpenConnectResponse["Key_stream_ID"] = it->second[0].ksid;
                std::string msg = jOpenConnectResponse.dump();

                //create packet
                HTTPMessage httpMessage;
                httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, msg, {
                  {"Content-Type", "application/json; charset=utf-8"},
                  {"Request URI", headerIn.GetUri() }
                });
                std::string hMessage = httpMessage.ToString();
                Ptr<Packet> packet = Create<Packet>(
                 (uint8_t*)(hMessage).c_str(),
                  hMessage.size()
                );
                NS_ASSERT(packet);

                Ptr<Socket> responseSocket = GetSocketFromHttp004AppQuery(it->second[0].source_sae);
                Http004AppQueryComplete(it->second[0].source_sae);
                HttpKMSCompleteQuery(dstKms);
                CheckSocketsKMS( dstKms ); //Check connection to dstKms
                Ptr<Socket> sendSocket = GetSendSocketKMS( dstKms ); //Obtain send socket object to reach dstKms
                NS_ASSERT(sendSocket);
                sendSocket->Send(packet);
            }else{
                //Respond to the QKDApp with QoS that can be offered! @toDo Trusted relay scenario
            }
        }

    }else{ //Status indicating error!
        std::string ksid = it->second[0].ksid;
        if(GetController()->GetRoute(dstSaeId).GetHop() == 1) //dstKms for point-to-point scenario!
            HttpKMSCompleteQuery(dstKms); //Point-to-point scenario. Response just as acknowledgement!
        else{
            //Check the error! @toDo Respond to peer QKDApp in case of Trusted relay scenario!
            HttpKMSCompleteQuery(dstKms);
        }
        auto it = m_associations004.find(ksid);
        if(it != m_associations004.end()){
            m_associations004.erase(it); //Myb not erase, but for a few seconds mark as closed, and then erase! @toDo
        }else{
          NS_FATAL_ERROR(this << "Closing non existing association!");
        }
    }

}

void
QKDKeyManagerSystemApplication::RegisterRequest(std::string ksid)
{
    NS_LOG_FUNCTION( this << ksid);
    auto it = m_associations004.find(ksid); //Find association entry identified with ksid
    if(it == m_associations004.end()){
      NS_LOG_DEBUG( this << "Key stream association identified with " << ksid << "does not exists!" );
      return;
    }

    Ipv4Address dstKms =(it->second).dstKmsAddr; //Read destination KMS address from the association entry
    CheckSocketsKMS( dstKms ); //Check connection to dstKms
    Ptr<Socket> sendSocket = GetSendSocketKMS( dstKms ); //Obtain send socket object to reach dstKms
    NS_ASSERT(sendSocket);

    std::string headerUri = "http://" + GetAddressString(dstKms);
    headerUri += "/api/v1/associations/register/" + ksid; //Create an URI for the register request

    //Create packet
    HTTPMessage httpMessage;
    httpMessage.CreateRequest(headerUri, "GET");
    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);

    HttpQuery query;
    query.method_type = REGISTER;
    query.ksid = ksid;
    HttpKMSAddQuery(dstKms, query); //Remember HTTP query to be able to map response later

    sendSocket->Send(packet); //Send the packet to dstKms
}

void
QKDKeyManagerSystemApplication::ProcessRegisterRequest( HTTPMessage headerIn , std::string ksid, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this << "Processing register request " << ksid);

    auto it = m_associations004.find(ksid); //Find association entry identified with ksid
    if(it != m_associations004.end() && ! ((it->second).peerRegistered))
        NS_LOG_FUNCTION(this << "Key stream session has been registered!");
    else if(it != m_associations004.end() && (it->second).peerRegistered )
        NS_LOG_FUNCTION(this << "Key stream session has already been registered!");
    else{
        NS_LOG_FUNCTION(this << "Key stream association identified with " << ksid << "does not exists!");
        return; //@toDo004
    }

   (it->second).peerRegistered = true; //The peer application is registered if not already

    //create packet
    HTTPMessage httpMessage;
    httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "", {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri() }
    });
    std::string hMessage = httpMessage.ToString();
    Ptr<Packet> packet = Create<Packet>(
     (uint8_t*)(hMessage).c_str(),
      hMessage.size()
    );
    NS_ASSERT(packet);

    CheckSocketsKMS( it->second.dstKmsAddr ); //Check connection to peer KMS!
    Ptr<Socket> sendSocket = GetSendSocketKMS( it->second.dstKmsAddr );
    NS_ASSERT(sendSocket);
    sendSocket->Send(packet);

    //If master KMS monitor association. If slave do nothing!
    if(it->second.srcNodeId > it->second.dstNodeId){
      NS_LOG_FUNCTION(this << "MASTER KMS 004!");
      CheckEtsi004Association(ksid); //KMS starts monitoring the active association
    }
}

void
QKDKeyManagerSystemApplication::ProcessRegisterResponse(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION( this << "Processing /register response!");
    std::vector<std::string> uriParams = ReadUri(headerIn.GetRequestUri());
    std::string ksid;
    NS_LOG_FUNCTION(this << uriParams[4] << uriParams[5]);
    if(uriParams[4] != "register"){
      NS_LOG_ERROR(this << "Not a register response! Invalid HTTP mapping!");
      return;
    }else if(!uriParams[5].empty())
      ksid = uriParams[5];

    auto it1 = m_associations004.find(ksid);
    if(it1 == m_associations004.end()){
      NS_LOG_ERROR(this << "Association with given KSID" << ksid << "cannot be found!");
      return;
    }

    Ipv4Address dstKms =(it1->second.dstKmsAddr);
    auto it = m_httpRequestsQueryKMS.find(dstKms);
    if(it == m_httpRequestsQueryKMS.end() ||(it->second).empty())
        NS_FATAL_ERROR( this << "Response cannot be mapped! HttpQuery empty!" );

    if(headerIn.GetStatus() == HTTPMessage::HttpStatus::Ok){
        NS_LOG_FUNCTION( this << "Successful notification REGISTER" );
        if(it1->second.srcNodeId > it1->second.dstNodeId){
          NS_LOG_FUNCTION(this << "MASTER KMS 004");
          CheckEtsi004Association(ksid);
        }
    }else{
        NS_LOG_FUNCTION( this << "/register error! Releasing established association" << ksid );
        if(it1 != m_associations004.end()){
            m_associations004.erase(it1); //Myb not erase, but for a few seconds mark as closed, and then erase! @toDo
        }else{
          NS_FATAL_ERROR(this << "Closing non existing association!");
        }
    }
    HttpKMSCompleteQuery(dstKms);

}

void
QKDKeyManagerSystemApplication::ProcessFillRequest(HTTPMessage headerIn, std::string resource, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this);

  std::string payload = headerIn.GetMessageBodyString();
  nlohmann::json jFillPayload;
  try{
    jFillPayload = nlohmann::json::parse(payload);
  }catch(...){
     NS_FATAL_ERROR( this << "JSON parse error!" );
  }

  //Read peer KM node ID
  /*uint32_t peerNodeId = 100000;
  std::string sBufferType, ksid;
  if(jFillPayload.contains("source_node_id"))
    peerNodeId = jFillPayload["source_node_id"];
  if(jFillPayload.contains("s_buffer_type"))
    sBufferType = jFillPayload["s_buffer_type"];

  if(sBufferType == "stream"){
    if(jFillPayload.contains("ksid"))
      ksid = jFillPayload["ksid"];
    else
      NS_FATAL_ERROR(this << "Mandatory parametar -- ksid -- not received");
  }*/

  uint32_t peerNodeId = 100000;
  std::string sBufferType, ksid;
  std::string fillReasonTag = "local_fill";

  if (jFillPayload.contains("source_node_id"))
    peerNodeId = jFillPayload["source_node_id"];

  if (jFillPayload.contains("s_buffer_type"))
    sBufferType = jFillPayload["s_buffer_type"];

  if (jFillPayload.contains("fill_reason"))
    fillReasonTag = jFillPayload["fill_reason"];

  if (sBufferType == "stream")
  {
    if (jFillPayload.contains("ksid"))
      ksid = jFillPayload["ksid"];
    else
      NS_FATAL_ERROR(this << "Mandatory parametar -- ksid -- not received");
  }

  /*QBuffer::ServeReason incomingServeReason = QBuffer::ServeReason::LOCAL_FILL;
  if (fillReasonTag == "relay_feed")
  {
    incomingServeReason = QBuffer::ServeReason::RELAY_FEED;
  }*/

  QBuffer::ServeReason incomingServeReason = QBuffer::ServeReason::LOCAL_FILL;
  if (fillReasonTag == "relay_feed")
  {
    incomingServeReason = QBuffer::ServeReason::RELAY_FEED;
  }
  else if (fillReasonTag == "preposition_feed")
  {
    incomingServeReason = QBuffer::ServeReason::LOCAL_FILL;
  }

  NS_ASSERT(peerNodeId != 100000);

  NS_LOG_FUNCTION(this << "sBufferType:" << sBufferType);

  Ptr<QBuffer> qBuffer = GetQBuffer(peerNodeId);
  Ptr<SBuffer> sBuffer;
  if(sBufferType != "stream")
  {
    sBuffer = GetSBuffer(peerNodeId, sBufferType);
    if(!sBuffer)
    { 
      NS_LOG_FUNCTION(this << "Establishment of relay s-Buffer!"); 
      uint32_t srcNodeId = GetNode()->GetId();
      uint32_t dstNodeId = peerNodeId;
      sBuffer = CreateRelaySBuffer(srcNodeId, dstNodeId, "(RELAY)");  
      m_keys_enc.insert(std::make_pair(peerNodeId, sBuffer)); //Store a pointer to new sBuffer
      m_keys_dec.insert(std::make_pair(peerNodeId, sBuffer)); //Store a pointer to new sBuffer
    }
  }else if(sBufferType == "stream"){
    auto it = m_associations004.find(ksid);
    if(it == m_associations004.end()){
      NS_FATAL_ERROR(this << "Unknown ksid" << ksid);
      return;
    }
    sBuffer = it->second.stre_buffer;
  }
  NS_ASSERT(sBuffer || qBuffer);

  /* //Obtain keys!
  bool storeSuccesfull = true;
  nlohmann::json resultKeyIds;*/

    //Obtain keys!
  bool storeSuccesfull = true;
  nlohmann::json resultKeyIds;

  uint32_t acceptedCount = 0;
  uint32_t rejectedCount = 0;
  uint32_t requestedKeyCount = 0;
  uint32_t missingKeyCount = 0;

  if (jFillPayload.contains("keys") && jFillPayload["keys"].is_array())
  {
    requestedKeyCount = static_cast<uint32_t>(jFillPayload["keys"].size());
  }


  //
  const bool traceA15EncStoreKms1 =
      (GetNode()->GetId() == 1) &&
      (resource == "sbuffers") &&
      (sBufferType == "enc");
      // záměrně NEfiltruju peerNodeId na 13/16/19,
      // ať znovu neskončíme prázdným logem; peerNodeId se vypíše v logu.

  if (traceA15EncStoreKms1)
  {
    NS_LOG_UNCOND("[A15-ENC-DST-STORE-BEGIN] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " peerNodeId=" << peerNodeId
                  << " requestedKeyCount=" << requestedKeyCount
                  << " sBufBits=" << sBuffer->GetBitCount()
                  << " sBufReadyBits=" << sBuffer->GetSBitCount()
                  << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                  << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                  << " qBufBits=" << qBuffer->GetBitCount());
  }
  //

  //int32_t acceptedCount = 0;
  //uint32_t rejectedCount = 0;
  /*for(nlohmann::json::iterator it = jFillPayload["keys"].begin(); it != jFillPayload["keys"].end(); ++it){
    Ptr<QKDKey> key = qBuffer->GetKey((it.value())["key_ID"] );
    if(key)
    {*/

  const bool traceEncSBufferKms1 =
    (GetNode()->GetId() == 1) &&
    (resource == "sbuffers") &&
    (sBufferType == "enc");

  if (traceEncSBufferKms1)
  {
    NS_LOG_UNCOND("[A15-ENC-SBUF-KMS1-BEGIN] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " peerNodeId=" << peerNodeId
                  << " requestedKeyCount=" << requestedKeyCount
                  << " sBufBits=" << sBuffer->GetBitCount()
                  << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                  << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                  << " sBufMmax=" << sBuffer->GetMmax()
                  << " qBufBits=" << qBuffer->GetBitCount());
  }
  
  for (nlohmann::json::iterator it = jFillPayload["keys"].begin();
       it != jFillPayload["keys"].end(); ++it)
  {
    std::string requestedKeyId = (it.value())["key_ID"];

    //Ptr<QKDKey> key = qBuffer->GetKey(requestedKeyId);
    /*Ptr<QKDKey> key = qBuffer->GetKey(requestedKeyId, true, incomingServeReason);
    if (!key)*/


    //
        const uint32_t qReqBefore = qBuffer->GetBitCount();
    const uint32_t qReqThrBits = qBuffer->GetMthr();
    const uint32_t qReqKeySizeBits = qBuffer->GetKeySize();

    uint32_t qReqAlignedHardFloorBits = m_relayHardFloorBits;
    if (qReqKeySizeBits > 0 && qReqAlignedHardFloorBits % qReqKeySizeBits != 0)
    {
      qReqAlignedHardFloorBits =
          ((qReqAlignedHardFloorBits + qReqKeySizeBits - 1) / qReqKeySizeBits) * qReqKeySizeBits;
    }

    const uint32_t qReqRelayFeedFloorBits = qBuffer->GetRelayFeedFloorBits();

    const uint32_t qReqFloorBits =
        (incomingServeReason == QBuffer::ServeReason::RELAY_FEED)
            ? qReqRelayFeedFloorBits
            : qReqThrBits;

    const uint32_t qReqEffectiveFloorBits =
        std::max(qReqFloorBits, qReqAlignedHardFloorBits);

    const uint32_t qReqProjectedAfterOneKey =
        (qReqKeySizeBits > 0 && qReqBefore >= qReqKeySizeBits)
            ? (qReqBefore - qReqKeySizeBits)
            : 0u;

    const bool qReqProjectedBelowThr =
        (qReqKeySizeBits > 0) &&
        (qReqBefore >= qReqKeySizeBits) &&
        (qReqProjectedAfterOneKey < qReqThrBits);

    const bool qReqProjectedBelowFloor =
        (qReqKeySizeBits > 0) &&
        (qReqBefore >= qReqKeySizeBits) &&
        (qReqProjectedAfterOneKey < qReqEffectiveFloorBits);

    if (incomingServeReason == QBuffer::ServeReason::RELAY_FEED ||
        qReqProjectedBelowThr ||
        qReqProjectedBelowFloor)
    {
      NS_LOG_UNCOND("[A20-FILL-REQ-QBUF-BEFORE] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " peerNodeId=" << peerNodeId
                    << " resource=" << resource
                    << " sBufferType=" << sBufferType
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((incomingServeReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " keyId=" << requestedKeyId
                    << " qBefore=" << qReqBefore
                    << " qThrBits=" << qReqThrBits
                    << " relayFeedFloorBits=" << qReqRelayFeedFloorBits
                    << " alignedHardFloorBits=" << qReqAlignedHardFloorBits
                    << " qEffectiveFloorBits=" << qReqEffectiveFloorBits
                    << " qKeySizeBits=" << qReqKeySizeBits
                    << " projectedAfterOneKey=" << qReqProjectedAfterOneKey
                    << " projectedBelowThr=" << (qReqProjectedBelowThr ? 1 : 0)
                    << " projectedBelowFloor=" << (qReqProjectedBelowFloor ? 1 : 0));
    }

    //Ptr<QKDKey> key = qBuffer->GetKey(requestedKeyId);
    Ptr<QKDKey> key = qBuffer->GetKey(requestedKeyId, true, incomingServeReason);

    const uint32_t qReqAfterAttempt = qBuffer->GetBitCount();

    if (!key)
    {
      missingKeyCount += 1;

      NS_LOG_UNCOND("[A11-FILL-REQ-KEY-MISS] kms=" << GetNode()->GetId()
              << " peerNodeId=" << peerNodeId
              << " resource=" << resource
              << " sBufferType=" << sBufferType
              << " fillReason=" << fillReasonTag
              << " keyId=" << requestedKeyId
              << " qBufBits=" << qBuffer->GetBitCount());

      continue;
    }

    ////
        const uint32_t qReqAfter = qBuffer->GetBitCount();
    const uint32_t qReqKeyBits = key->GetSizeInBits();

    const bool qReqBelowThrAfter = (qReqAfter < qReqThrBits);
    const bool qReqBelowFloorAfter = (qReqAfter < qReqEffectiveFloorBits);

    const bool qReqCrossedThr =
        (qReqBefore >= qReqThrBits) &&
        (qReqAfter < qReqThrBits);

    const bool qReqCrossedFloor =
        (qReqBefore >= qReqEffectiveFloorBits) &&
        (qReqAfter < qReqEffectiveFloorBits);

    if (incomingServeReason == QBuffer::ServeReason::RELAY_FEED ||
        qReqBelowThrAfter ||
        qReqBelowFloorAfter ||
        qReqCrossedThr ||
        qReqCrossedFloor)
    {
      NS_LOG_UNCOND("[A20-FILL-REQ-QBUF-AFTER] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " peerNodeId=" << peerNodeId
                    << " resource=" << resource
                    << " sBufferType=" << sBufferType
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((incomingServeReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " keyId=" << requestedKeyId
                    << " keyBits=" << qReqKeyBits
                    << " qBefore=" << qReqBefore
                    << " qAfter=" << qReqAfter
                    << " qAfterAttempt=" << qReqAfterAttempt
                    << " qThrBits=" << qReqThrBits
                    << " relayFeedFloorBits=" << qReqRelayFeedFloorBits
                    << " alignedHardFloorBits=" << qReqAlignedHardFloorBits
                    << " qEffectiveFloorBits=" << qReqEffectiveFloorBits
                    << " belowThrAfter=" << (qReqBelowThrAfter ? 1 : 0)
                    << " belowFloorAfter=" << (qReqBelowFloorAfter ? 1 : 0)
                    << " crossedThr=" << (qReqCrossedThr ? 1 : 0)
                    << " crossedFloor=" << (qReqCrossedFloor ? 1 : 0));
    }

    if (qReqBelowFloorAfter)
    {
      NS_LOG_UNCOND("[A20-FLOOR-BREACH] t=" << Simulator::Now().GetSeconds()
                    << " source=ProcessFillRequest"
                    << " kms=" << GetNode()->GetId()
                    << " peerNodeId=" << peerNodeId
                    << " resource=" << resource
                    << " sBufferType=" << sBufferType
                    << " fillReason=" << fillReasonTag
                    << " serveReason="
                    << ((incomingServeReason == QBuffer::ServeReason::RELAY_FEED)
                          ? "relay_feed" : "local_fill")
                    << " keyId=" << requestedKeyId
                    << " keyBits=" << qReqKeyBits
                    << " qBefore=" << qReqBefore
                    << " qAfter=" << qReqAfter
                    << " qThrBits=" << qReqThrBits
                    << " relayFeedFloorBits=" << qReqRelayFeedFloorBits
                    << " alignedHardFloorBits=" << qReqAlignedHardFloorBits
                    << " qEffectiveFloorBits=" << qReqEffectiveFloorBits);
    }
    ////


    if (key)
    {
      NS_LOG_FUNCTION(this << key->GetId() << key->GetKeyString());
      NS_LOG_FUNCTION(this << "Let's try to save key " << key->GetId() << " in sBuffer: " << sBuffer->GetDescription() );
      storeSuccesfull = true;
      if(sBufferType != "stream")
      { 
        /*storeSuccesfull = sBuffer->StoreKey(key, true);
        if(!storeSuccesfull)
        {
          NS_LOG_FUNCTION(this << "Unable to store key " << key->GetId() << " in SBUFFER! Return it back to QBuffer!");
          qBuffer->StoreKey(key, true);
        }
        else
        {
          sBuffer->MarkKey( key->GetId(), QKDKey::READY );
        }*/
        storeSuccesfull = sBuffer->StoreKey(key, true);

        if(!storeSuccesfull)
        {
          rejectedCount += 1;

          NS_LOG_UNCOND("[A11-FILL-REQ-KEY-AFTER] kms=" << GetNode()->GetId()
                        << " peerNodeId=" << peerNodeId
                        << " resource=" << resource
                        << " sBufferType=" << sBufferType
                        << " keyId=" << key->GetId()
                        << " result=REJECT"
                        << " sBufState=" << sBuffer->GetState()
                        << " sBufBits=" << sBuffer->GetBitCount()
                        << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                        << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                        << " sBufMmax=" << sBuffer->GetMmax()
                        << " qBufBitsBeforeReturn=" << qBuffer->GetBitCount());

          if (traceA15EncStoreKms1)
          {
            NS_LOG_UNCOND("[A15-ENC-DST-STORE] t=" << Simulator::Now().GetSeconds()
                          << " kms=" << GetNode()->GetId()
                          << " peerNodeId=" << peerNodeId
                          << " keyId=" << key->GetId()
                          << " result=REJECT"
                          << " sBufBits=" << sBuffer->GetBitCount()
                          << " sBufReadyBits=" << sBuffer->GetSBitCount()
                          << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                          << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                          << " qBufBitsBeforeReturn=" << qBuffer->GetBitCount());
          }

          qBuffer->StoreKey(key, true);

          NS_LOG_UNCOND("[A11-FILL-REQ-KEY-RETURN] kms=" << GetNode()->GetId()
                        << " peerNodeId=" << peerNodeId
                        << " keyId=" << key->GetId()
                        << " qBufBitsAfterReturn=" << qBuffer->GetBitCount());

          if (traceEncSBufferKms1)
          {
            NS_LOG_UNCOND("[A15-ENC-SBUF-KMS1-KEY] t=" << Simulator::Now().GetSeconds()
                          << " kms=" << GetNode()->GetId()
                          << " peerNodeId=" << peerNodeId
                          << " keyId=" << key->GetId()
                          << " result=REJECT"
                          << " sBufBits=" << sBuffer->GetBitCount()
                          << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                          << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                          << " qBufBitsBeforeReturn=" << qBuffer->GetBitCount());
          }
        }
        else
        {
          acceptedCount += 1;

          sBuffer->MarkKey(key->GetId(), QKDKey::READY);

          //
          if (traceA15EncStoreKms1)
          {
            NS_LOG_UNCOND("[A15-ENC-DST-READY] t=" << Simulator::Now().GetSeconds()
                          << " kms=" << GetNode()->GetId()
                          << " peerNodeId=" << peerNodeId
                          << " keyId=" << key->GetId()
                          << " result=READY"
                          << " sBufBits=" << sBuffer->GetBitCount()
                          << " sBufReadyBits=" << sBuffer->GetSBitCount()
                          << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                          << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                          << " qBufBits=" << qBuffer->GetBitCount());
          }
          //

          NS_LOG_UNCOND("[A11-FILL-REQ-KEY-AFTER] kms=" << GetNode()->GetId()
                        << " peerNodeId=" << peerNodeId
                        << " resource=" << resource
                        << " sBufferType=" << sBufferType
                        << " keyId=" << key->GetId()
                        << " result=ACCEPT"
                        << " sBufState=" << sBuffer->GetState()
                        << " sBufBits=" << sBuffer->GetBitCount()
                        << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                        << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                        << " sBufMmax=" << sBuffer->GetMmax()
                        << " qBufBits=" << qBuffer->GetBitCount());

          if (traceEncSBufferKms1)
          {
            NS_LOG_UNCOND("[A15-ENC-SBUF-KMS1-KEY] t=" << Simulator::Now().GetSeconds()
                          << " kms=" << GetNode()->GetId()
                          << " peerNodeId=" << peerNodeId
                          << " keyId=" << key->GetId()
                          << " result=ACCEPT"
                          << " sBufBits=" << sBuffer->GetBitCount()
                          << " sBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                          << " sBufTotalKeys=" << sBuffer->GetSKeyCount()
                          << " qBufBits=" << qBuffer->GetBitCount());
          }
        }

      } else {
        sBuffer->InsertKeyToStreamSession(key); //Insert key to stream directly
      }
      if(storeSuccesfull)
        resultKeyIds["keys_accepted"].push_back( { {"key_ID", key->GetId()} } );
      else
        resultKeyIds["keys_rejected"].push_back( { {"key_ID", key->GetId()} } );
    } 
  }

  NS_LOG_FUNCTION(this << "FILL complete, check the state of S-Buffer" << sBuffer->GetSKeyCount());
  NS_LOG_FUNCTION(this << "FILL complete, but how many in default size: " << sBuffer->GetDefaultKeyCount() << sBuffer->GetKeySize()); 

  UpdateLinkState(peerNodeId);

    NS_LOG_UNCOND("[A11-FILL-REQ-SUMMARY] kms=" << GetNode()->GetId()
                << " peerNodeId=" << peerNodeId
                << " resource=" << resource
                << " sBufferType=" << sBufferType
                << " requestedKeyCount=" << requestedKeyCount
                << " acceptedCount=" << acceptedCount
                << " rejectedCount=" << rejectedCount
                << " missingKeyCount=" << missingKeyCount
                << " finalSBufBits=" << sBuffer->GetBitCount()
                << " finalSBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                << " finalSBufTotalKeys=" << sBuffer->GetSKeyCount()
                << " finalQBufBits=" << qBuffer->GetBitCount());

    if (traceA15EncStoreKms1)
    {
      NS_LOG_UNCOND("[A15-ENC-DST-STORE-SUMMARY] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " peerNodeId=" << peerNodeId
                    << " requestedKeyCount=" << requestedKeyCount
                    << " acceptedCount=" << acceptedCount
                    << " rejectedCount=" << rejectedCount
                    << " missingKeyCount=" << missingKeyCount
                    << " finalSBufBits=" << sBuffer->GetBitCount()
                    << " finalSBufReadyBits=" << sBuffer->GetSBitCount()
                    << " finalSBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                    << " finalSBufTotalKeys=" << sBuffer->GetSKeyCount()
                    << " finalQBufBits=" << qBuffer->GetBitCount());
    }

    if (traceEncSBufferKms1)
    {
      NS_LOG_UNCOND("[A15-ENC-SBUF-KMS1-SUMMARY] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " peerNodeId=" << peerNodeId
                    << " requestedKeyCount=" << requestedKeyCount
                    << " acceptedCount=" << acceptedCount
                    << " rejectedCount=" << rejectedCount
                    << " missingKeyCount=" << missingKeyCount
                    << " finalSBufBits=" << sBuffer->GetBitCount()
                    << " finalSBufDefaultKeys=" << sBuffer->GetDefaultKeyCount()
                    << " finalSBufTotalKeys=" << sBuffer->GetSKeyCount()
                    << " finalQBufBits=" << qBuffer->GetBitCount());
    }

  //
  /*if (resource == "sbuffers" &&
    sBufferType == "enc" &&
    acceptedCount > 0)
  {

     const uint32_t feederReadyBits =
      sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize();

  const uint32_t acceptedBits =
      acceptedCount * sBuffer->GetKeySize();

  auto itPending = m_relayOwnerAssistPendingByNextHop.find(peerNodeId);
  if (itPending != m_relayOwnerAssistPendingByNextHop.end() &&
      itPending->second.armed)
  {
    const uint32_t relayDst = itPending->second.relayDstKmNodeId;
    const uint32_t grantedBits = itPending->second.grantedBits;
    const uint32_t assistedRelayDst = relayDst;

    uint32_t committedBits = acceptedBits;
    if (grantedBits > 0 && committedBits > grantedBits)
    {
      committedBits = grantedBits;
    }

    if (relayDst != 0 && committedBits > 0)
    {
      m_relayBorrowedBitsByDst[relayDst] += committedBits;
      m_relayBorrowEventsByDst[relayDst] += 1ull;

      g_relayBorrowedBitsByDstKm[relayDst] += committedBits;
      g_relayBorrowEventsByDstKm[relayDst] += 1ull;

      NS_LOG_UNCOND("[A11-OWNER-ASSIST-COMMIT] kms=" << GetNode()->GetId()
                    << " nextHop=" << peerNodeId
                    << " relayDst=" << relayDst
                    << " acceptedCount=" << acceptedCount
                    << " acceptedBits=" << acceptedBits
                    << " grantedBits=" << grantedBits
                    << " committedBits=" << committedBits
                    << " feederReadyBits=" << feederReadyBits);
    }

    itPending->second = PendingRelayOwnerAssist{};

    NS_LOG_UNCOND("[A11-OWNER-ASSIST-CLEAR] kms=" << GetNode()->GetId()
                  << " nextHop=" << peerNodeId
                  << " relayDst=" << relayDst
                  << " acceptedCount=" << acceptedCount
                  << " feederReadyBits=" << feederReadyBits);
  }


    NS_LOG_UNCOND("[A11-RECHECK-AFTER-ASSIST] kms=" << GetNode()->GetId()
              << " feederNextHop=" << peerNodeId
              << " relayDst=" << assistedRelayDst
              << " feederReadyBits=" << feederReadyBits);

    Simulator::ScheduleNow(
        &QKDKeyManagerSystemApplication::SBufferClientCheck,
        this,
        assistedRelayDst);
  }*/
  //

  if (resource == "sbuffers" &&
    sBufferType == "enc" &&
    acceptedCount > 0)
  {
    const uint32_t feederReadyBits =
        sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize();

    const uint32_t acceptedBits =
        acceptedCount * sBuffer->GetKeySize();

    auto itPending = m_relayOwnerAssistPendingByNextHop.find(peerNodeId);
    if (itPending != m_relayOwnerAssistPendingByNextHop.end() &&
        itPending->second.armed)
    {
      const uint32_t relayDst = itPending->second.relayDstKmNodeId;
      const uint32_t grantedBits = itPending->second.grantedBits;
      const uint32_t assistedRelayDst = relayDst;
      const bool wasPreposition = itPending->second.preposition;
      const uint32_t stageRequestedBits = itPending->second.requestedBits;

      uint32_t committedBits = acceptedBits;

      // A20 hard stage cap:
      // acceptedBits can be larger because a normal/local feeder fill may deliver
      // more keys while an owner-assist stage is pending. For A20, however, one
      // path stage may commit at most the requested path-stage budget.
      uint32_t stageCapBits = stageRequestedBits;

      if (m_enableRelayPathTargetPropagation &&
          !wasPreposition &&
          relayDst != 0)
      {
        if (m_relayBorrowBatchCapBits > 0)
        {
          stageCapBits =
              (stageCapBits > 0)
                  ? std::min(stageCapBits, m_relayBorrowBatchCapBits)
                  : m_relayBorrowBatchCapBits;
        }
      }

      if (stageCapBits > 0 && committedBits > stageCapBits)
      {
        committedBits = stageCapBits;
      }

      if (grantedBits > 0 && committedBits > grantedBits)
      {
        committedBits = grantedBits;
      }

      NS_LOG_UNCOND("[A20-COMMIT-CAP] kms=" << GetNode()->GetId()
                    << " nextHop=" << peerNodeId
                    << " relayDst=" << relayDst
                    << " acceptedBits=" << acceptedBits
                    << " grantedBits=" << grantedBits
                    << " stageRequestedBits=" << stageRequestedBits
                    << " batchCapBits=" << m_relayBorrowBatchCapBits
                    << " committedBits=" << committedBits
                    << " wasPreposition=" << (wasPreposition ? 1 : 0));

      if (m_enableRelayPathTargetPropagation &&
          relayDst != 0 &&
          committedBits == 0)
      {
        RecordRelayPathTxnStage(relayDst,
                                GetNode()->GetId(),
                                peerNodeId,
                                stageRequestedBits,
                                0);

        FinishRelayPathTxn(relayDst, "stage_fail_zero_commit");
      }

      /////////////////////////////////////////////////////////////////////
            if (relayDst != 0 && committedBits > 0)
      {
        bool a20StageValidForSideEffects = true;

        // In A20 message-based mode, first validate that this physical
        // owner-assist response belongs to an active path transaction.
        // If not, it must be a real drop: no statistics, no winner lease,
        // no threshold update, no logical path propagation.
        if (m_enableRelayPathTargetPropagation)
        {
          a20StageValidForSideEffects = false;

          RecordRelayPathTxnStage(relayDst,
                                  GetNode()->GetId(),
                                  peerNodeId,
                                  stageRequestedBits,
                                  committedBits);

          uint64_t txId = 0;
          uint32_t originKmNodeId = GetNode()->GetId();
          uint32_t upstreamKmNodeId = 0;
          bool hasActivePathTxn = false;

          auto itTxn = m_relayPathTxnByDst.find(relayDst);
          if (itTxn != m_relayPathTxnByDst.end())
          {
            const double nowSec = Simulator::Now().GetSeconds();
            RelayPathTxnState& st = itTxn->second;

            if (st.active &&
                st.waitingAck &&
                nowSec <= st.validUntilSec &&
                st.txId != 0)
            {
              hasActivePathTxn = true;
              a20StageValidForSideEffects = true;

              txId = st.txId;
              originKmNodeId =
                  (st.originKmNodeId != 0)
                      ? st.originKmNodeId
                      : GetNode()->GetId();

              upstreamKmNodeId = st.upstreamKmNodeId;
              st.downstreamKmNodeId = peerNodeId;
            }
          }

          if (!hasActivePathTxn)
          {
            NS_LOG_UNCOND("[A20-PATH-BORROW-STALE-STAGE-DROP] kms=" << GetNode()->GetId()
                          << " nextHop=" << peerNodeId
                          << " relayDst=" << relayDst
                          << " committedBits=" << committedBits
                          << " reason=no_active_path_txn");
          }
          else
          {
            const uint32_t localPathRemainingBefore =
                PeekRelayPathTicketRemainingBits(relayDst);

            if (localPathRemainingBefore > 0)
            {
              ConsumeRelayPathTicketBits(relayDst, committedBits);

              const uint32_t localPathRemainingAfter =
                  PeekRelayPathTicketRemainingBits(relayDst);

              NS_LOG_UNCOND("[A18-PATH-TICKET-UPSTREAM-CONSUME] kms=" << GetNode()->GetId()
                            << " nextHop=" << peerNodeId
                            << " relayDst=" << relayDst
                            << " committedBits=" << committedBits
                            << " remainingBeforeBits=" << localPathRemainingBefore
                            << " remainingAfterBits=" << localPathRemainingAfter);
            }
            else
            {
              NS_LOG_UNCOND("[A18-PATH-TICKET-UPSTREAM-NONE] kms=" << GetNode()->GetId()
                            << " nextHop=" << peerNodeId
                            << " relayDst=" << relayDst
                            << " committedBits=" << committedBits
                            << " action=NO_LOCAL_TICKET");
            }

            const bool finalRelayStage = (peerNodeId == relayDst);

            NS_LOG_UNCOND("[A20-FINAL-CHECK] kms=" << GetNode()->GetId()
                          << " peerNodeId=" << peerNodeId
                          << " relayDst=" << relayDst
                          << " stageRequestedBits=" << stageRequestedBits
                          << " committedBits=" << committedBits
                          << " localPathRemainingBefore=" << localPathRemainingBefore
                          << " localPathRemainingAfter="
                          << PeekRelayPathTicketRemainingBits(relayDst)
                          << " finalRelayStage=" << (finalRelayStage ? 1 : 0)
                          << " txId=" << txId
                          << " origin=" << originKmNodeId
                          << " upstream=" << upstreamKmNodeId);

            if (finalRelayStage)
            {
              NS_LOG_UNCOND("[A20-PATH-TXN-FINAL] kms=" << GetNode()->GetId()
                            << " nextHop=" << peerNodeId
                            << " relayDst=" << relayDst
                            << " committedBits=" << committedBits
                            << " txId=" << txId
                            << " origin=" << originKmNodeId
                            << " upstream=" << upstreamKmNodeId);

              if (upstreamKmNodeId != 0 &&
                  originKmNodeId != GetNode()->GetId())
              {
                SendRelayPathBorrowAck(upstreamKmNodeId,
                                       relayDst,
                                       txId,
                                       originKmNodeId,
                                       committedBits,
                                       true,
                                       "stage_success_final_relay_kms");

                FinishRelayPathTxn(relayDst,
                                   "stage_success_final_relay_kms_ack_sent_upstream");
              }
              else
              {
                // Direct one-hop path where the source itself is also the final relay stage.
                m_relayBorrowEventsByDst[relayDst] += 1ull;

                FinishRelayPathTxn(relayDst,
                                   "stage_success_final_relay_kms_source_local");
              }
            }
            else
            {
              SendRelayPathBorrowRequest(peerNodeId,
                                         relayDst,
                                         committedBits,
                                         txId,
                                         originKmNodeId);

              NS_LOG_UNCOND("[A20-PATH-BORROW-REQ-DOWNSTREAM-SENT] kms=" << GetNode()->GetId()
                            << " nextHop=" << peerNodeId
                            << " relayDst=" << relayDst
                            << " committedBits=" << committedBits
                            << " txId=" << txId
                            << " origin=" << originKmNodeId);
            }
          }
        }

        if (a20StageValidForSideEffects)
        {
          m_relayBorrowedBitsByDst[relayDst] += committedBits;

          // In A20 message-based mode this is only a physical stage.
          // Logical path event is counted only at source after ACK.
          if (!m_enableRelayPathTargetPropagation)
          {
            m_relayBorrowEventsByDst[relayDst] += 1ull;
          }

          NoteSuccessfulBorrow(relayDst, peerNodeId, committedBits);
          ActivateBorrowWinnerLease(peerNodeId, relayDst);

          // requester-side mirror of threshold drop
          Ptr<QBuffer> ownerAssistQBuffer = GetQBuffer(peerNodeId);
          NS_ASSERT(ownerAssistQBuffer);

          const uint32_t oldThrBits  = ownerAssistQBuffer->GetMthr();
          const uint32_t keySizeBits = ownerAssistQBuffer->GetKeySize();
          const uint32_t qLevelAfter = ownerAssistQBuffer->GetBitCount();

          uint32_t newThrBits = qLevelAfter;

          // align to key size
          newThrBits -= (newThrBits % keySizeBits);

          uint32_t alignedHardFloorBits = m_relayHardFloorBits;
          if (alignedHardFloorBits % keySizeBits != 0)
          {
            alignedHardFloorBits =
                ((alignedHardFloorBits + keySizeBits - 1) / keySizeBits) * keySizeBits;
          }

          const uint32_t effectiveFloorBits =
              std::max(ownerAssistQBuffer->GetRelayFeedFloorBits(), alignedHardFloorBits);

          // never below relay floor nor hard floor
          newThrBits = std::max(newThrBits, effectiveFloorBits);

          // threshold may only go down, never up
          newThrBits = std::min(newThrBits, oldThrBits);

          if (newThrBits != oldThrBits)
          {
            ownerAssistQBuffer->SetMthr(newThrBits);
            ownerAssistQBuffer->SetThresholdBase(newThrBits);
            ownerAssistQBuffer->HoldManualThresholdFor(m_relayFeederBorrowCooldownSec);

            NS_LOG_UNCOND("[A16-OWNER-ASSIST-LOCAL-THR-SET] kms=" << GetNode()->GetId()
                          << " nextHop=" << peerNodeId
                          << " relayDst=" << relayDst
                          << " oldThrBits=" << oldThrBits
                          << " newThrBits=" << newThrBits
                          << " qLevelAfter=" << qLevelAfter
                          << " effectiveFloorBits=" << effectiveFloorBits
                          << " cooldownUntil="
                          << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));

            if (relayDst == 19)
            {
              NS_LOG_UNCOND("[A17-FAR-HOP-THR] t=" << Simulator::Now().GetSeconds()
                            << " kms=" << GetNode()->GetId()
                            << " nextHop=" << peerNodeId
                            << " relayDst=" << relayDst
                            << " oldThrBits=" << oldThrBits
                            << " newThrBits=" << newThrBits
                            << " qLevelAfter=" << qLevelAfter
                            << " cooldownUntil="
                            << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));
            }
          }
          else
          {
            NS_LOG_UNCOND("[A16-OWNER-ASSIST-LOCAL-THR-KEEP] kms=" << GetNode()->GetId()
                          << " nextHop=" << peerNodeId
                          << " relayDst=" << relayDst
                          << " thrBits=" << oldThrBits
                          << " qLevelAfter=" << qLevelAfter);

            if (relayDst == 19)
            {
              NS_LOG_UNCOND("[A17-FAR-HOP-THR-KEEP] t=" << Simulator::Now().GetSeconds()
                            << " kms=" << GetNode()->GetId()
                            << " nextHop=" << peerNodeId
                            << " relayDst=" << relayDst
                            << " thrBits=" << oldThrBits
                            << " qLevelAfter=" << qLevelAfter);
            }
          }

          if (wasPreposition)
          {
            NS_LOG_UNCOND("[A15-PREPOSITION-COMMIT] kms=" << GetNode()->GetId()
                          << " nextHop=" << peerNodeId
                          << " relayDst=" << relayDst
                          << " acceptedCount=" << acceptedCount
                          << " acceptedBits=" << acceptedBits
                          << " grantedBits=" << grantedBits
                          << " committedBits=" << committedBits
                          << " feederReadyBits=" << feederReadyBits);
          }
          else
          {
            NS_LOG_UNCOND("[A11-OWNER-ASSIST-COMMIT] kms=" << GetNode()->GetId()
                          << " nextHop=" << peerNodeId
                          << " relayDst=" << relayDst
                          << " acceptedCount=" << acceptedCount
                          << " acceptedBits=" << acceptedBits
                          << " grantedBits=" << grantedBits
                          << " committedBits=" << committedBits
                          << " feederReadyBits=" << feederReadyBits);
          }
        }
        else
        {
          NS_LOG_UNCOND("[A20-STALE-STAGE-SIDEEFFECT-SKIP] kms=" << GetNode()->GetId()
                        << " nextHop=" << peerNodeId
                        << " relayDst=" << relayDst
                        << " committedBits=" << committedBits
                        << " reason=skip_stats_lease_threshold_commit_for_stale_stage");
        }
      }

      itPending->second = PendingRelayOwnerAssist{};

      if (wasPreposition)
      {
        NS_LOG_UNCOND("[A15-PREPOSITION-CLEAR] kms=" << GetNode()->GetId()
                      << " nextHop=" << peerNodeId
                      << " relayDst=" << relayDst
                      << " acceptedCount=" << acceptedCount
                      << " feederReadyBits=" << feederReadyBits);
      }
      else
      {
        NS_LOG_UNCOND("[A11-OWNER-ASSIST-CLEAR] kms=" << GetNode()->GetId()
                      << " nextHop=" << peerNodeId
                      << " relayDst=" << relayDst
                      << " acceptedCount=" << acceptedCount
                      << " feederReadyBits=" << feederReadyBits);
      }

      uint32_t recheckTarget = peerNodeId;

      auto itRelayRecheck = m_keys_enc.find(assistedRelayDst);
      if (itRelayRecheck != m_keys_enc.end() &&
          itRelayRecheck->second &&
          itRelayRecheck->second->GetType() == SBuffer::Type::RELAY_SBUFFER)
      {
        // Source-side / true relay-buffer case:
        // a dedicated RELAY_SBUFFER for this relay destination exists locally.
        recheckTarget = assistedRelayDst;
      }
      else
      {
        // Forwarding-path case:
        // owner assist committed into LOCAL feeder SBuffer(nextHop, enc),
        // so we must recheck the feeder peer, not final relayDst.
        recheckTarget = peerNodeId;
      }

      NS_LOG_UNCOND("[A11-RECHECK-AFTER-ASSIST] kms=" << GetNode()->GetId()
                    << " feederNextHop=" << peerNodeId
                    << " relayDst=" << assistedRelayDst
                    << " recheckTarget=" << recheckTarget
                    << " feederReadyBits=" << feederReadyBits);

      Simulator::ScheduleNow(
          &QKDKeyManagerSystemApplication::SBufferClientCheck,
          this,
          recheckTarget);

      /*const bool wasPreposition = itPending->second.preposition;

      if (relayDst != 0 && committedBits > 0)
      {
        m_relayBorrowedBitsByDst[relayDst] += committedBits;
        m_relayBorrowEventsByDst[relayDst] += 1ull;

        if (wasPreposition)
        {
          NS_LOG_UNCOND("[A15-PREPOSITION-COMMIT] kms=" << GetNode()->GetId()
                        << " nextHop=" << peerNodeId
                        << " relayDst=" << relayDst
                        << " acceptedCount=" << acceptedCount
                        << " acceptedBits=" << acceptedBits
                        << " grantedBits=" << grantedBits
                        << " committedBits=" << committedBits
                        << " feederReadyBits=" << feederReadyBits);
        }
        else
        {
          NS_LOG_UNCOND("[A11-OWNER-ASSIST-COMMIT] kms=" << GetNode()->GetId()
                        << " nextHop=" << peerNodeId
                        << " relayDst=" << relayDst
                        << " acceptedCount=" << acceptedCount
                        << " acceptedBits=" << acceptedBits
                        << " grantedBits=" << grantedBits
                        << " committedBits=" << committedBits
                        << " feederReadyBits=" << feederReadyBits);
        }
      }

      itPending->second = PendingRelayOwnerAssist{};

      if (wasPreposition)
      {
        NS_LOG_UNCOND("[A15-PREPOSITION-CLEAR] kms=" << GetNode()->GetId()
                      << " nextHop=" << peerNodeId
                      << " relayDst=" << relayDst
                      << " acceptedCount=" << acceptedCount
                      << " feederReadyBits=" << feederReadyBits);
      }
      else
      {
        NS_LOG_UNCOND("[A11-OWNER-ASSIST-CLEAR] kms=" << GetNode()->GetId()
                      << " nextHop=" << peerNodeId
                      << " relayDst=" << relayDst
                      << " acceptedCount=" << acceptedCount
                      << " feederReadyBits=" << feederReadyBits);
      }

      NS_LOG_UNCOND("[A11-RECHECK-AFTER-ASSIST] kms=" << GetNode()->GetId()
                    << " feederNextHop=" << peerNodeId
                    << " relayDst=" << assistedRelayDst
                    << " feederReadyBits=" << feederReadyBits);

      Simulator::ScheduleNow(
          &QKDKeyManagerSystemApplication::SBufferClientCheck,
          this,
          assistedRelayDst);*/
    }
  }
 
  HTTPMessage httpMessage; 
  if(storeSuccesfull)
  { 
    NS_LOG_FUNCTION(this << resultKeyIds.dump());
    httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, resultKeyIds.dump(), {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri() }
    });
  }else{
    httpMessage.CreateResponse(HTTPMessage::HttpStatus::NotAcceptable, resultKeyIds.dump(), {
      {"Content-Type", "application/json; charset=utf-8"},
      {"Request URI", headerIn.GetUri() }
    });
  } 
  std::string hMessage = httpMessage.ToString();
  Ptr<Packet> packet = Create<Packet>(
   (uint8_t*)(hMessage).c_str(),
    hMessage.size()
  );
  NS_ASSERT(packet);

  NS_LOG_FUNCTION( this << "Sending response" << packet->GetUid() << packet->GetSize() << hMessage );
  //Ipv4Address peerKMAddress = GetController()->GetRoute(peerNodeId).GetNextHopAddress();
  Ipv4Address peerKMAddress = GetPeerKmAddress(peerNodeId);
  CheckSocketsKMS(peerKMAddress);
  Ptr<Socket> sendSocket = GetSendSocketKMS(peerKMAddress);
  NS_ASSERT(sendSocket);
  sendSocket->Send(packet);
}

void
QKDKeyManagerSystemApplication::ProcessFillResponse(HTTPMessage headerIn, Ipv4Address from)
{
  NS_LOG_FUNCTION(this << headerIn.GetRequestUri());

  //Ipv4Address peerAddress = GetDestinationKmsAddress(socket);
  Ipv4Address dstKms { ReadUri(headerIn.GetRequestUri())[0].c_str() };
  auto it = m_httpRequestsQueryKMS.find(dstKms);
  for(;;){
    if(it == m_httpRequestsQueryKMS.end() ||(it->second).empty())
      NS_FATAL_ERROR( this << "Response cannot be mapped! HttpQuery empty!" );
    if(it->second[0].method_type != FILL){
      NS_LOG_ERROR(this << "invalid mapping");
      HttpKMSCompleteQuery(dstKms);
    }else
      break;
    NS_LOG_FUNCTION(this << it->second[0].method_type << it->second[0].sBuffer);
  }
 
  if(headerIn.GetStatus() == HTTPMessage::HttpStatus::Ok)
  { //ACK message
    NS_LOG_FUNCTION(this << "We received HTTP OK(ack)!");  
  }else{
    NS_LOG_ERROR(this << " *** Unexpected error received! *** ");
  }

  std::string payload { headerIn.GetMessageBodyString() };
  nlohmann::json resultKeyIds;
  try{
    resultKeyIds = nlohmann::json::parse(payload);
  }catch(...){
    NS_FATAL_ERROR(this << "json parse error");
  }

  uint32_t peerNodeId =(it->second)[0].peerNodeId; 
  Ptr<QBuffer> qBuffer = GetQBuffer(peerNodeId);
  std::string sBufferType =(it->second)[0].sBuffer;
  Ptr<SBuffer> sBuffer;
  if(sBufferType == "enc" || sBufferType == "dec"){
    sBuffer = GetSBuffer(peerNodeId, sBufferType);
    NS_ASSERT(sBuffer);
  }else{ //Find stream buffer
    auto it {m_associations004.find(sBufferType)};
    if(it == m_associations004.end())
      NS_FATAL_ERROR(this << "unknwon ksid" << sBufferType);
    else
      sBuffer = it->second.stre_buffer;
  }
  std::vector<std::string> keyIds =(it->second)[0].keyIds;

    uint32_t acceptedKeyCount = 0;

  bool armedRelayBorrow = false;
  PendingRelayBorrowFill pendingRelayBorrow;

  auto borrowIt = m_pendingRelayBorrowFillByNextHop.find(peerNodeId);
  if (sBufferType == "enc" &&
      borrowIt != m_pendingRelayBorrowFillByNextHop.end() &&
      borrowIt->second.armed)
  {
    armedRelayBorrow = true;
    pendingRelayBorrow = borrowIt->second;

    NS_LOG_UNCOND("[A11-BORROW-FILL-RESPONSE] kms=" << GetNode()->GetId()
                  << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                  << " nextHop=" << peerNodeId
                  << " armedAtSec=" << pendingRelayBorrow.armedAtSec);
  }

  NS_LOG_FUNCTION(this << "First take all ACCEPTED keys from response. Mark them ready. Remove them from local keyIds!");
  for(nlohmann::json::iterator it = resultKeyIds["keys_accepted"].begin(); it != resultKeyIds["keys_accepted"].end(); ++it)
  {
    std::string keyId {(it.value())["key_ID"]};
    auto a { std::find( keyIds.begin(), keyIds.end(), keyId ) };
    if(a != keyIds.end())
      keyIds.erase(a);
    else
      NS_FATAL_ERROR(this << "unknown key " <<(it.value())["key_ID"]);

          acceptedKeyCount += 1;

    if(sBufferType == "enc" || sBufferType == "dec"){
      sBuffer->MarkKey( keyId, QKDKey::READY );
    } else {
      //association move keys from its store to stream
      //Ptr<QKDKey> key { sBuffer->QBuffer::GetKey(keyId) }; //This will remove key from store!
      Ptr<QKDKey> key { sBuffer->GetKey(keyId, false) }; //This will remove key from store!
      if(key)
      {
        key->SwitchToState( QKDKey::READY );
        sBuffer->InsertKeyToStreamSession(key);
      } else{
        NS_FATAL_ERROR(this << "unknown key " << keyId);
      }
    }
  }

  //CHECK rejected keyIds 
  NS_LOG_FUNCTION(this << "Now check REJECTED keys from response. Return them to QBuffer!");
  for(nlohmann::json::iterator it = resultKeyIds["keys_rejected"].begin(); it != resultKeyIds["keys_rejected"].end(); ++it)
  {
    std::string keyId {(it.value())["key_ID"]};
    auto a { std::find( keyIds.begin(), keyIds.end(), keyId ) };
    if(a != keyIds.end())
      keyIds.erase(a);
    else
      NS_FATAL_ERROR(this << "unknown key " <<(it.value())["key_ID"]);

    NS_LOG_FUNCTION(this << "Return key " << keyId << " to QBuffer!");
    Ptr<QKDKey> key = sBuffer->GetKey( keyId, false);
    key->SwitchToState( QKDKey::READY );
    qBuffer->StoreKey(key, false);
  }

  NS_LOG_FUNCTION(this << "FILL complete, check the state of S-Buffer: " << sBuffer->GetSKeyCount());

  /*UpdateLinkState(peerNodeId);
  //Then remaining keys in keyIds should be marked obsolute! This will remove them from store!
  NS_LOG_FUNCTION(this << "rejected keys " << keyIds.size() << keyIds);
  for(const auto& el: keyIds)
    sBuffer->MarkKey(el, QKDKey::OBSOLETE); //This will remove key from store!

  HttpKMSCompleteQuery(dstKms);*/

    UpdateLinkState(peerNodeId);
  //Then remaining keys in keyIds should be marked obsolute! This will remove them from store!
  NS_LOG_FUNCTION(this << "rejected keys " << keyIds.size() << keyIds);

  NS_LOG_UNCOND("[A11-FILL-RSP-SUMMARY] kms=" << GetNode()->GetId()
              << " peerNodeId=" << peerNodeId
              << " sBufferType=" << sBufferType
              << " acceptedKeyCount=" << acceptedKeyCount
              << " rejectedKeyCount=" << keyIds.size()
              << " feederReadyBits=" << sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize()
              << " qBufBits=" << qBuffer->GetBitCount()
              << " httpStatus=" << static_cast<uint32_t>(headerIn.GetStatus()));

    LogSBufferDiag("SBUF-DIAG",
                 std::string("kms_fill_response_") + sBufferType,
                 peerNodeId,
                 sBufferType,
                 sBuffer,
                 "",
                 acceptedKeyCount * sBuffer->GetKeySize());

  ///
  const uint32_t feederReadyBitsAfterResponse =
    sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize();

  std::vector<uint32_t> relayWakeList;

  if (!armedRelayBorrow &&
      sBufferType == "enc" &&
      acceptedKeyCount > 0)
  {
    for (const auto& kv : m_keys_enc)
    {
      const uint32_t relayDst = kv.first;
      Ptr<SBuffer> cand = kv.second;

      if (!cand)
      {
        continue;
      }

      if (cand->GetType() != SBuffer::Type::RELAY_SBUFFER)
      {
        continue;
      }

      if (cand->GetState() == 0) // READY
      {
        continue;
      }

      QKDLocationRegisterEntry conn = GetController()->GetRoute(relayDst);
      if (conn.GetNextHop() != peerNodeId)
      {
        continue;
      }

      relayWakeList.push_back(relayDst);

      NS_LOG_UNCOND("[A11-RECHECK-AFTER-FILL-ARM] kms=" << GetNode()->GetId()
                    << " feederNextHop=" << peerNodeId
                    << " relayDst=" << relayDst
                    << " feederReadyBits=" << feederReadyBitsAfterResponse);
    }
  }
  ///

  for(const auto& el: keyIds)
    sBuffer->MarkKey(el, QKDKey::OBSOLETE); //This will remove key from store!

  // A11 pending guard:
  // LOCAL feeder fill for this peerNodeId is no longer in flight.
  if (sBufferType == "enc" || sBufferType == "dec")
  {
    m_relayLocalFillPendingByNextHop[peerNodeId] = false;

    NS_LOG_UNCOND("[A11-LOCAL-FILL-PENDING-CLEAR] kms=" << GetNode()->GetId()
    << " nextHop=" << peerNodeId
    << " sBufferType=" << sBufferType
    << " feederReadyBits=" << feederReadyBitsAfterResponse);
  }

    if (armedRelayBorrow)
  {
    const uint32_t feederReadyBitsAfter =
        sBuffer->GetDefaultKeyCount() * sBuffer->GetKeySize();

    const uint32_t qLevelAfter = qBuffer->GetBitCount();

    const uint32_t belowThrAfterBits =
        (qLevelAfter < pendingRelayBorrow.qThrBits)
            ? (pendingRelayBorrow.qThrBits - qLevelAfter)
            : 0u;

    uint32_t committedBits = acceptedKeyCount * sBuffer->GetKeySize();
    if (committedBits > pendingRelayBorrow.grantedBorrowBits)
    {
      committedBits = pendingRelayBorrow.grantedBorrowBits;
    }

    uint32_t committedReserveBits = pendingRelayBorrow.reserveUsedBelowThrBits;
    uint32_t committedServedBelowThrBits = pendingRelayBorrow.servedWhileBelowThrBits;

    if (pendingRelayBorrow.grantedBorrowBits > 0 &&
        committedBits < pendingRelayBorrow.grantedBorrowBits)
    {
      committedReserveBits =
          static_cast<uint32_t>(
              (uint64_t(pendingRelayBorrow.reserveUsedBelowThrBits) * committedBits) /
              pendingRelayBorrow.grantedBorrowBits);

      committedServedBelowThrBits =
          static_cast<uint32_t>(
              (uint64_t(pendingRelayBorrow.servedWhileBelowThrBits) * committedBits) /
              pendingRelayBorrow.grantedBorrowBits);
    }

    if (committedBits > 0 && feederReadyBitsAfter > 0)
    {
      AppendRelayBorrowTrace(
          GetNode()->GetId(),
          pendingRelayBorrow.relayDstKmNodeId,
          pendingRelayBorrow.nextHop,
          m_relayBorrowPolicyRaw,
          pendingRelayBorrow.feederBitsBefore,
          pendingRelayBorrow.encDemand,
          pendingRelayBorrow.feederNeedBits,
          pendingRelayBorrow.borrowBudgetBits,
          pendingRelayBorrow.allocatedBorrowBits,
          committedBits,
          feederReadyBitsAfter,
          pendingRelayBorrow.qLevelBefore,
          qLevelAfter,
          pendingRelayBorrow.qThrBits,
          pendingRelayBorrow.relayFloorBits,
          pendingRelayBorrow.qBorrowWindowBits,
          pendingRelayBorrow.belowThrBeforeBits,
          belowThrAfterBits,
          committedReserveBits,
          committedServedBelowThrBits,
          pendingRelayBorrow.minRemainingAboveFloorBits,
          pendingRelayBorrow.nearFloorEvents);

      m_relayBorrowedBitsByDst[pendingRelayBorrow.relayDstKmNodeId] += committedBits;
      m_relayBelowThrBitsByDst[pendingRelayBorrow.relayDstKmNodeId] += committedReserveBits;
      m_relayServedWhileBelowThrBitsByDst[pendingRelayBorrow.relayDstKmNodeId] += committedServedBelowThrBits;

      // A20: this is a stage-level commit. The logical borrow event is counted
      // at the source only after RELAY_PATH_BORROW_ACK returns.
      if (!m_enableRelayPathTargetPropagation)
      {
        m_relayBorrowEventsByDst[pendingRelayBorrow.relayDstKmNodeId] += 1ull;
      }

      /*NoteSuccessfulBorrow(pendingRelayBorrow.relayDstKmNodeId,
                           pendingRelayBorrow.nextHop,
                           committedBits);

      ActivateBorrowWinnerLease(pendingRelayBorrow.nextHop,
                                pendingRelayBorrow.relayDstKmNodeId);

      NS_LOG_UNCOND("[A11-BORROW-FILL-COMMIT] kms=" << GetNode()->GetId()
                    << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                    << " nextHop=" << pendingRelayBorrow.nextHop
                    << " committedBits=" << committedBits
                    << " acceptedKeyCount=" << acceptedKeyCount
                    << " feederReadyBitsAfter=" << feederReadyBitsAfter
                    << " qLevelAfter=" << qLevelAfter);*/

      NoteSuccessfulBorrow(pendingRelayBorrow.relayDstKmNodeId,
                     pendingRelayBorrow.nextHop,
                     committedBits);

      ActivateBorrowWinnerLease(pendingRelayBorrow.nextHop,
                                pendingRelayBorrow.relayDstKmNodeId);


      const uint32_t oldThrBits = qBuffer->GetMthr();
      const uint32_t keySizeBits = qBuffer->GetKeySize();

      // nový globální threshold = stav po borrow commitu,
      // ale nikdy ne níž než relay floor
      uint32_t newThrBits = qLevelAfter;

      // zarovnání na velikost klíče
      newThrBits -= (newThrBits % keySizeBits);

      // pojistka: aspoň relay floor
      /*newThrBits = std::max(newThrBits, pendingRelayBorrow.relayFloorBits);

      // pojistka: threshold smíme jen snižovat, ne zvyšovat
      newThrBits = std::min(newThrBits, oldThrBits);*/

      ///////
              const uint32_t proposedNewThrBeforeFloor = newThrBits;

      uint32_t alignedHardFloorBitsForThr = m_relayHardFloorBits;
      if (keySizeBits > 0 && alignedHardFloorBitsForThr % keySizeBits != 0)
      {
        alignedHardFloorBitsForThr =
            ((alignedHardFloorBitsForThr + keySizeBits - 1) / keySizeBits) * keySizeBits;
      }

      const uint32_t effectiveFloorBitsForThr =
          std::max(pendingRelayBorrow.relayFloorBits, alignedHardFloorBitsForThr);

      NS_LOG_UNCOND("[A20-THR-UPDATE-CHECK] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " nextHop=" << pendingRelayBorrow.nextHop
                    << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                    << " oldThrBits=" << oldThrBits
                    << " proposedNewThrBeforeFloor=" << proposedNewThrBeforeFloor
                    << " currentCodeRelayFloorBits=" << pendingRelayBorrow.relayFloorBits
                    << " alignedHardFloorBits=" << alignedHardFloorBitsForThr
                    << " effectiveFloorBits=" << effectiveFloorBitsForThr
                    << " qLevelAfter=" << qLevelAfter
                    << " qBelowEffectiveFloor=" << ((qLevelAfter < effectiveFloorBitsForThr) ? 1 : 0)
                    << " proposedBelowEffectiveFloor="
                    << ((proposedNewThrBeforeFloor < effectiveFloorBitsForThr) ? 1 : 0));

      // DEBUG RUN: zatím necháváme původní chování.
      // Pokud log ukáže proposedBelowEffectiveFloor=1 nebo qBelowEffectiveFloor=1,
      // bude další oprava nahradit pendingRelayBorrow.relayFloorBits za effectiveFloorBitsForThr.
      newThrBits = std::max(newThrBits, pendingRelayBorrow.relayFloorBits);

      // pojistka: threshold smíme jen snižovat, ne zvyšovat
      newThrBits = std::min(newThrBits, oldThrBits);

      /////////

      /*if (newThrBits != oldThrBits)
      {
        qBuffer->SetMthr(newThrBits);

        // pokud už máš doplněné body 1-2 v q-buffer.{h,cc}, nech i tento řádek:
        qBuffer->SetThresholdBase(newThrBits);

        NS_LOG_UNCOND("[A16-GLOBAL-THR-SET] kms=" << GetNode()->GetId()
                      << " nextHop=" << pendingRelayBorrow.nextHop
                      << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                      << " oldThrBits=" << oldThrBits
                      << " newThrBits=" << newThrBits
                      << " qLevelAfter=" << qLevelAfter
                      << " relayFloorBits=" << pendingRelayBorrow.relayFloorBits
                      << " cooldownUntil="
                      << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));
      }*/

      if (newThrBits != oldThrBits)
      {
        qBuffer->SetMthr(newThrBits);
        qBuffer->SetThresholdBase(newThrBits);
        qBuffer->HoldManualThresholdFor(m_relayFeederBorrowCooldownSec);

        NS_LOG_UNCOND("[A16-GLOBAL-THR-SET] kms=" << GetNode()->GetId()
                      << " nextHop=" << pendingRelayBorrow.nextHop
                      << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                      << " oldThrBits=" << oldThrBits
                      << " newThrBits=" << newThrBits
                      << " qLevelAfter=" << qLevelAfter
                      << " relayFloorBits=" << pendingRelayBorrow.relayFloorBits
                      << " cooldownUntil="
                      << (Simulator::Now().GetSeconds() + m_relayFeederBorrowCooldownSec));
      }
      else
      {
        NS_LOG_UNCOND("[A16-GLOBAL-THR-KEEP] kms=" << GetNode()->GetId()
                      << " nextHop=" << pendingRelayBorrow.nextHop
                      << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                      << " thrBits=" << oldThrBits
                      << " qLevelAfter=" << qLevelAfter
                      << " relayFloorBits=" << pendingRelayBorrow.relayFloorBits);
      }

      // starý credit model už nechceme
      m_relayEmergencyCreditBitsByNextHop.erase(pendingRelayBorrow.nextHop);

      Ptr<SBuffer> feederEncCredit = GetSBuffer(pendingRelayBorrow.nextHop, "enc");
      NS_ASSERT(feederEncCredit);

      const uint32_t creditCapBits =
      pendingRelayBorrow.qThrBits > pendingRelayBorrow.relayFloorBits
          ? (pendingRelayBorrow.qThrBits - pendingRelayBorrow.relayFloorBits)
          : 0u;

      // ACTIVE deficit after committed borrow:
      // this is the actual shift of the temporary moving threshold
      const uint32_t activeDeficitBits =
          (qLevelAfter < pendingRelayBorrow.qThrBits)
              ? (pendingRelayBorrow.qThrBits - qLevelAfter)
              : 0u;

      if (activeDeficitBits > 0)
      {
        auto& emergencyCreditBits =
            m_relayEmergencyCreditBitsByNextHop[pendingRelayBorrow.nextHop];

        emergencyCreditBits = std::min(creditCapBits, activeDeficitBits);

        NS_LOG_UNCOND("[A16-CREDIT-SET] kms=" << GetNode()->GetId()
                      << " nextHop=" << pendingRelayBorrow.nextHop
                      << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                      << " qThrBits=" << pendingRelayBorrow.qThrBits
                      << " qLevelAfter=" << qLevelAfter
                      << " activeDeficitBits=" << activeDeficitBits
                      << " activeQThrBits="
                      << (pendingRelayBorrow.qThrBits - emergencyCreditBits)
                      << " creditCapBits=" << creditCapBits);
      }
      else
      {
        m_relayEmergencyCreditBitsByNextHop.erase(pendingRelayBorrow.nextHop);

        NS_LOG_UNCOND("[A16-CREDIT-CLEAR] kms=" << GetNode()->GetId()
                      << " nextHop=" << pendingRelayBorrow.nextHop
                      << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                      << " qThrBits=" << pendingRelayBorrow.qThrBits
                      << " qLevelAfter=" << qLevelAfter);
      }

      NS_LOG_UNCOND("[A11-BORROW-FILL-COMMIT] kms=" << GetNode()->GetId()
              << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
              << " nextHop=" << pendingRelayBorrow.nextHop
              << " committedBits=" << committedBits
              << " acceptedKeyCount=" << acceptedKeyCount
              << " grantedBorrowBits=" << pendingRelayBorrow.grantedBorrowBits
              << " feederReadyBitsAfter=" << feederReadyBitsAfter
              << " qLevelAfter=" << qLevelAfter
              << " reserveCommittedBits=" << committedReserveBits
              << " servedBelowThrCommittedBits=" << committedServedBelowThrBits);
    }
    else
    {
      AppendRelayBorrowTrace(
          GetNode()->GetId(),
          pendingRelayBorrow.relayDstKmNodeId,
          pendingRelayBorrow.nextHop,
          m_relayBorrowPolicyRaw,
          pendingRelayBorrow.feederBitsBefore,
          pendingRelayBorrow.encDemand,
          pendingRelayBorrow.feederNeedBits,
          pendingRelayBorrow.borrowBudgetBits,
          pendingRelayBorrow.allocatedBorrowBits,
          0,
          feederReadyBitsAfter,
          pendingRelayBorrow.qLevelBefore,
          qLevelAfter,
          pendingRelayBorrow.qThrBits,
          pendingRelayBorrow.relayFloorBits,
          pendingRelayBorrow.qBorrowWindowBits,
          pendingRelayBorrow.belowThrBeforeBits,
          belowThrAfterBits,
          0,
          0,
          0,
          0);

      NS_LOG_UNCOND("[A11-BORROW-FILL-CANCEL] kms=" << GetNode()->GetId()
                    << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
                    << " nextHop=" << pendingRelayBorrow.nextHop
                    << " acceptedKeyCount=" << acceptedKeyCount
                    << " feederReadyBitsAfter=" << feederReadyBitsAfter
                    << " qLevelAfter=" << qLevelAfter);
    }

    //m_pendingRelayBorrowFillByNextHop.erase(pendingRelayBorrow.nextHop);

    NS_LOG_UNCOND("[A18-PENDING-BORROW-CLEAR] kms=" << GetNode()->GetId()
              << " relayDst=" << pendingRelayBorrow.relayDstKmNodeId
              << " nextHop=" << pendingRelayBorrow.nextHop
              << " eraseKey=" << pendingRelayBorrow.nextHop);

    m_pendingRelayBorrowFillByNextHop.erase(pendingRelayBorrow.nextHop);
  }

  HttpKMSCompleteQuery(dstKms);

    uint32_t winnerFirstRelayDst = 0;

  if (m_enableRelayFixedWinnerDebug && m_relayFixedWinnerDst != 0)
  {
    winnerFirstRelayDst = m_relayFixedWinnerDst;
  }
  else
  {
    winnerFirstRelayDst = GetProtectedRelayWinnerForNextHop(peerNodeId);
  }

  if (winnerFirstRelayDst != 0)
  {
    auto itFront = std::find(relayWakeList.begin(),
                             relayWakeList.end(),
                             winnerFirstRelayDst);

    if (itFront != relayWakeList.end() && itFront != relayWakeList.begin())
    {
      std::rotate(relayWakeList.begin(), itFront, itFront + 1);
    }
  }

    for (uint32_t relayDst : relayWakeList)
  {
    const bool isWinnerFirst =
        (winnerFirstRelayDst != 0) &&
        (relayDst == winnerFirstRelayDst);

    if (isWinnerFirst)
    {
      NS_LOG_UNCOND("[A17-WINNER-FIRST-DISPATCH] kms=" << GetNode()->GetId()
                    << " feederNextHop=" << peerNodeId
                    << " relayDst=" << relayDst
                    << " order=front"
                    << " feederReadyBits=" << feederReadyBitsAfterResponse);
    }

    NS_LOG_UNCOND("[A11-RECHECK-AFTER-FILL] kms=" << GetNode()->GetId()
                  << " feederNextHop=" << peerNodeId
                  << " relayDst=" << relayDst
                  << " feederReadyBits=" << feederReadyBitsAfterResponse);

    Simulator::ScheduleNow(
        &QKDKeyManagerSystemApplication::SBufferClientCheck,
        this,
        relayDst);
  }

}


void
QKDKeyManagerSystemApplication::ProcessSKeyCreateRequest (HTTPMessage headerIn,
                                                          Ptr<Socket> socket)
{
  NS_LOG_FUNCTION (this << socket);

  std::string payload = headerIn.GetMessageBodyString ();
  nlohmann::json jPayload;
  try
    {
      jPayload = nlohmann::json::parse (payload);
    }
  catch (...)
    {
      NS_FATAL_ERROR (this << "JSON parse error!");
    }

  // Read JSON parameters
  uint32_t keySize {0}, keyNumber {0};
  std::vector<std::string> candidateSetIds {}, supplyKeyIds {};
  std::string surplusKeyId, targetSaeId;

  uint32_t peerNodeId;
  if (jPayload.contains ("source_node_id"))
    {
      peerNodeId = jPayload["source_node_id"];
    }
  if (jPayload.contains ("target_SAE_ID"))
    {
      targetSaeId = jPayload["target_SAE_ID"];
    }
  if (jPayload.contains ("key_size"))
    {
      keySize = jPayload["key_size"];
    }
  if (jPayload.contains ("key_number"))
    {
      keyNumber = jPayload["key_number"];
    }
  if (jPayload.contains ("supply_key_ID"))
    {
      for (nlohmann::json::iterator it = jPayload["supply_key_ID"].begin ();
           it != jPayload["supply_key_ID"].end ();
           ++it)
        {
          supplyKeyIds.push_back ((it.value ())["key_ID"]);
        }
    }
  if (jPayload.contains ("candidate_set_ID"))
    {
      for (nlohmann::json::iterator it = jPayload["candidate_set_ID"].begin ();
           it != jPayload["candidate_set_ID"].end ();
           ++it)
        {
          candidateSetIds.push_back ((it.value ())["key_ID"]);
        }
    }

  NS_ASSERT (keySize || keyNumber);
  NS_ASSERT (!supplyKeyIds.empty () || !candidateSetIds.empty ()
             || !targetSaeId.empty ());

  // We read the request values, now we should create supply keys
  NS_LOG_FUNCTION (this
                   << "\nSource KM node ID:\t" << peerNodeId
                   << "\nTarget SAE ID:" << targetSaeId
                   << "\nKey size:\t" << keySize
                   << "\nKey number:\t" << keyNumber
                   << "\nSupply key IDs:\t" << supplyKeyIds
                   << "\nCandidateSetIDs:" << candidateSetIds);

  Ptr<SBuffer> sBuffer = GetSBuffer (peerNodeId, "dec");
  NS_ASSERT (sBuffer);

  if (sBuffer)
    {
      // celkový počet bitů, které musíme složit
      uint32_t targetSize = keySize * keyNumber;
      std::string mergedKey {};
      Ptr<QKDKey> tempKey;

      bool keysOk = true; // pokud selže GetKey/GetHalfKey, nastaví se na false

      for (size_t i = 0; i < candidateSetIds.size (); ++i)
        {
          const std::string &id = candidateSetIds[i];

          if (i != candidateSetIds.size () - 1)
            {
              // plné klíče
              tempKey = sBuffer->GetKey (id, true); // může vrátit nullptr

              if (!tempKey)
                {
                  NS_LOG_ERROR (this
                                << " ProcessSKeyCreateRequest: GetKey(" << id
                                << ") returned NULL – key not found in SBuffer");
                  keysOk = false;
                  break;
                }

              mergedKey += tempKey->GetKeyString ();
              NS_LOG_FUNCTION (this << "em94 targetSize=" << targetSize
                                    << " merged=" << mergedKey.size () * 8
                                    << " bits");
            }
          else
            {
              // poslední klíč – bereme jen tolik, kolik chybí
              uint32_t mergedBits = mergedKey.size () * 8;

              if (mergedBits >= targetSize)
                {
                  // už máme dost bitů, poslední kandidát ani nepotřebujeme
                  NS_LOG_WARN (this
                               << " ProcessSKeyCreateRequest: mergedBits="
                               << mergedBits
                               << " >= targetSize=" << targetSize
                               << ", skipping last candidate " << id);
                  break;
                }

              uint32_t size = targetSize - mergedBits;
              NS_LOG_FUNCTION (this << "em95 targetSize=" << targetSize
                                    << " merged=" << mergedBits
                                    << " need=" << size << "\n" << mergedKey);

              tempKey = sBuffer->GetHalfKey (id, size); // může vrátit nullptr

              if (!tempKey)
                {
                  NS_LOG_ERROR (this
                                << " ProcessSKeyCreateRequest: GetHalfKey("
                                << id << ", " << size
                                << ") returned NULL – key not found or too "
                                   "short in SBuffer");
                  keysOk = false;
                  break;
                }

              mergedKey += tempKey->GetKeyString ();
            }
        }

      // pokud se nepodařilo získat všechny klíče, ukončíme bez pádu
      if (!keysOk)
        {
          NS_LOG_ERROR (this << " ProcessSKeyCreateRequest: insufficient or "
                                "inconsistent key material in SBuffer – aborting "
                                "supply-key creation");
          return;
        }

      // vytvoření jednotlivých supply klíčů
      for (size_t i = 0; i < supplyKeyIds.size (); ++i)
        {
          // TODO: ideálně použít keyNumber, zatím stejně jako původní kód
          std::string keyString = mergedKey.substr (0, keySize / 8);
          mergedKey.erase (0, keySize / 8);

          Ptr<QKDKey> skey = CreateObject<QKDKey> (supplyKeyIds[i], keyString);
          sBuffer->StoreSupplyKey (skey);
        }

      // create packet – HTTP 200 OK
      HTTPMessage httpMessage;
      httpMessage.CreateResponse (
          HTTPMessage::HttpStatus::Ok,
          "",
          {
              {"Content-Type", "application/json; charset=utf-8"},
              {"Request URI",  headerIn.GetUri()}
          });

      std::string hMessage = httpMessage.ToString ();
      Ptr<Packet> packet = Create<Packet> (
          (uint8_t *) (hMessage).c_str (),
          hMessage.size ());
      NS_ASSERT (packet);

      QKDLocationRegisterEntry conn =
          GetController ()->GetRoute (peerNodeId); // Get route information
      Ipv4Address dstKms = conn.GetDestinationKmsAddress ();
      CheckSocketsKMS (dstKms);          // Check connection to peer KMS!
      Ptr<Socket> sendSocket = GetSendSocketKMS (dstKms);
      NS_ASSERT (sendSocket);
      sendSocket->Send (packet);

      NS_LOG_FUNCTION (this << "Sending packet id " << packet->GetUid ()
                            << " of size " << packet->GetSize ());
      // SendToSocketPairKMS(socket, packet);
    }
  else
    {
      NS_FATAL_ERROR (this << "No s-buffer found for this connection!");
    }
}



/* //old
void
QKDKeyManagerSystemApplication::ProcessSKeyCreateRequest(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION( this << socket );
    std::string payload = headerIn.GetMessageBodyString();
    nlohmann::json jPayload;
    try {
        jPayload = nlohmann::json::parse(payload);
    } catch(...) {
        NS_FATAL_ERROR( this << "JSON parse error!" );
    }
    //Read JSON parameters
    uint32_t keySize {0}, keyNumber {0};
    std::vector<std::string> candidateSetIds {}, supplyKeyIds {};
    std::string surplusKeyId, targetSaeId;

    uint32_t peerNodeId;
    if(jPayload.contains("source_node_id"))
      peerNodeId = jPayload["source_node_id"];
    if(jPayload.contains("target_SAE_ID"))
      targetSaeId = jPayload["target_SAE_ID"];
    if(jPayload.contains("key_size"))
        keySize = jPayload["key_size"];
    if(jPayload.contains("key_number"))
        keyNumber = jPayload["key_number"]; 
    if(jPayload.contains("supply_key_ID")){
        for(
          nlohmann::json::iterator it = jPayload["supply_key_ID"].begin();
          it != jPayload["supply_key_ID"].end();
          ++it
        ){
            supplyKeyIds.push_back((it.value())["key_ID"]);
          }
    }
    if(jPayload.contains("candidate_set_ID")){
        for(
          nlohmann::json::iterator it = jPayload["candidate_set_ID"].begin();
          it != jPayload["candidate_set_ID"].end();
          ++it
        )
          candidateSetIds.push_back((it.value())["key_ID"]);
    }
    NS_ASSERT(keySize || keyNumber);
    NS_ASSERT(!supplyKeyIds.empty() || !candidateSetIds.empty() || !targetSaeId.empty());

    //We read the request values, now we should create supply keys
    NS_LOG_FUNCTION(this << "\nSource KM node ID:\t" << peerNodeId
        << "\nTarget SAE ID:" << targetSaeId << "\nKey size:\t" << keySize
        << "\nKey number:\t" << keyNumber << "\nSupply key IDs:\t"<< supplyKeyIds
        << "\nCandidateSetIDs:" << candidateSetIds);

    Ptr<SBuffer> sBuffer = GetSBuffer(peerNodeId, "dec");
    NS_ASSERT(sBuffer);
    if(sBuffer)
    {
      //We assume that all keys exists and we can create supply keys!
      uint32_t targetSize = keySize*keyNumber;
      std::string mergedKey {};
      Ptr<QKDKey> tempKey;
      for(size_t i = 0; i < candidateSetIds.size(); i++)
      {
        if(i != candidateSetIds.size()-1)
        {
          tempKey = sBuffer->GetKey(candidateSetIds[i], true);
          mergedKey += tempKey->GetKeyString(); //GetKey will also remove key from SBuffer
          NS_LOG_FUNCTION(this << "em94" << targetSize << mergedKey);
        }else{
          uint32_t size = targetSize - mergedKey.size()*8;
          NS_LOG_FUNCTION(this << "em95" << targetSize << mergedKey.size()*8 << size << "\n" << mergedKey);
          mergedKey +=(sBuffer->GetHalfKey(candidateSetIds[i], size))->GetKeyString(); //This function should modify key
        }
      }

      for(size_t i = 0; i < supplyKeyIds.size(); i++)
      { //Should use keyNumber but the previus read is invalid! @toDo
        std::string keyString = mergedKey.substr(0, keySize/8);
        mergedKey.erase(0, keySize/8);
        Ptr<QKDKey> skey = CreateObject<QKDKey>(supplyKeyIds[i], keyString);
        sBuffer->StoreSupplyKey(skey);
      }

      //create packet
      HTTPMessage httpMessage;
      httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, "", {
        {"Content-Type", "application/json; charset=utf-8"},
        {"Request URI", headerIn.GetUri() }
      });
      std::string hMessage = httpMessage.ToString();
      Ptr<Packet> packet = Create<Packet>(
       (uint8_t*)(hMessage).c_str(),
        hMessage.size()
      );
      NS_ASSERT(packet);

      QKDLocationRegisterEntry conn = GetController()->GetRoute(peerNodeId); //Get route information
      Ipv4Address dstKms = conn.GetDestinationKmsAddress();
      CheckSocketsKMS( dstKms ); //Check connection to peer KMS!
      Ptr<Socket> sendSocket = GetSendSocketKMS( dstKms );
      NS_ASSERT(sendSocket);
      sendSocket->Send(packet);

      NS_LOG_FUNCTION( this << "Sending packed id " << packet->GetUid() << " of size " << packet->GetSize());

      //SendToSocketPairKMS(socket, packet);

    }else
        NS_FATAL_ERROR( this << "No s-buffer found for this connection!" );

}
*/

void
QKDKeyManagerSystemApplication::ProcessSKeyCreateResponse(HTTPMessage headerIn, Ptr<Socket> socket)
{
    NS_LOG_FUNCTION(this);
    std::string payload = headerIn.GetMessageBodyString(); //Read payload

    std::vector<std::string> uriParams {ReadUri(headerIn.GetRequestUri())};

    Ipv4Address peerAddress = uriParams[0].c_str();
    auto it = m_httpRequestsQueryKMS.find(peerAddress);
    if(it == m_httpRequestsQueryKMS.end()){
      NS_LOG_ERROR(this);
      return;
    }

    if(headerIn.GetStatus() == HTTPMessage::HttpStatus::Ok)
    { //ACK message

      NS_LOG_FUNCTION(this << "We received HTTP OK(ack)!");

      if(it->second[0].surplus_key_ID.empty())
      { //There is nothing to perform on this ACK response
        NS_LOG_FUNCTION(this << "2895");
        HttpKMSCompleteQuery(peerAddress);
        return;
      }

      Ptr<SBuffer> sBuffer = GetSBuffer(it->second[0].peerNodeId, "enc");
      NS_ASSERT(sBuffer);
      std::string surplusKeyId {(it->second[0]).surplus_key_ID};
      sBuffer->MarkKey(surplusKeyId, QKDKey::READY);

    }else{
        NS_LOG_ERROR(this << "Unexpected error");
    }

    NS_LOG_FUNCTION(this << "2908");
    HttpKMSCompleteQuery(peerAddress);
}

void
QKDKeyManagerSystemApplication::ProcessKMSCloseRequest(HTTPMessage headerIn, Ptr<Socket> socket, std::string ksid)
{
    NS_LOG_FUNCTION(this << ksid);
    std::string payload = headerIn.GetMessageBodyString(); //Read the packet payload
    nlohmann::json jcloseRequest;
    try {
        jcloseRequest = nlohmann::json::parse(payload);
    } catch(...) {
        NS_FATAL_ERROR(this << "json parse error");
    }

    std::string surplusKeyId {};
    uint32_t syncIndex {0};
    if(jcloseRequest.contains("surplus_key_ID"))
        surplusKeyId = jcloseRequest["surplus_key_ID"];
    if(jcloseRequest.contains("sync_index"))
        syncIndex = jcloseRequest["sync_index"];

    auto it = m_associations004.find(ksid);
    if(it == m_associations004.end()){ //Key stream association does not exists(peer error, or association already released)
        NS_LOG_DEBUG(this << "unknown ksid " << ksid);

        //create packet
        HTTPMessage httpMessage;
        httpMessage.CreateResponse(HTTPMessage::HttpStatus::NotAcceptable, "", {
          {"Content-Type", "application/json; charset=utf-8"},
          {"Request URI", headerIn.GetUri() }
        });
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);

        NS_LOG_FUNCTION(this << "packet sent " << packet->GetUid() << packet->GetSize());
        CheckSocketsKMS( it->second.dstKmsAddr ); //Check connection to peer KMS!
        Ptr<Socket> sendSocket = GetSendSocketKMS( it->second.dstKmsAddr );
        NS_ASSERT(sendSocket);
        sendSocket->Send(packet);

    }else{
        it->second.peerRegistered = false; //QKDApp is no longer registered for particular association!
        bool empty {false};
        uint32_t localSyncIndex {0};
        if(it->second.stre_buffer->GetStreamKeyCount()) //Replica association buffer is not empty!
            localSyncIndex = it->second.stre_buffer->GetNextIndex(); //The oldest index in dedicated association buffer!
        else
            empty = true;

        if(!surplusKeyId.empty() && syncIndex < localSyncIndex) //Only if peer KMS dedicated association buffer is not empty(known by the surplusKeyId presence)
            syncIndex = localSyncIndex; //KMSs synchronize on largest index that exists at both peers!

        bool flag {false};
        if(empty && !surplusKeyId.empty())
            flag = true; //If replica empty, primary not. Replica sends flag insted of index!

        if(GetNode()->GetId() < it->second.dstNodeId) //Is master? If master schedule!
          ReleaseAssociation(ksid, surplusKeyId, syncIndex);
        else
          ScheduleReleaseAssociation(Time("20ms"), "ReleaseAssociation", ksid, surplusKeyId, syncIndex);

        nlohmann::json jresponse;
        if(!flag){
            if(!surplusKeyId.empty())
                jresponse["sync_index"] = syncIndex;
        }else
            jresponse["flag_empty"] = true;

        //create packet
        HTTPMessage httpMessage;
        httpMessage.CreateResponse(HTTPMessage::HttpStatus::Ok, jresponse.dump(), {
          {"Content-Type", "application/json; charset=utf-8"},
          {"Request URI", headerIn.GetUri()}
        });
        std::string hMessage = httpMessage.ToString();
        Ptr<Packet> packet = Create<Packet>(
         (uint8_t*)(hMessage).c_str(),
          hMessage.size()
        );
        NS_ASSERT(packet);

        NS_LOG_FUNCTION(this << "packet sent" << packet->GetUid() << packet->GetSize());
        CheckSocketsKMS( it->second.dstKmsAddr ); //Check connection to peer KMS!
        Ptr<Socket> sendSocket = GetSendSocketKMS( it->second.dstKmsAddr );
        NS_ASSERT(sendSocket);
        sendSocket->Send(packet);

    }
}

void
QKDKeyManagerSystemApplication::ReleaseAssociation(std::string ksid, std::string surplusKeyId, uint32_t syncIndex)
{
  NS_LOG_FUNCTION(this << ksid << surplusKeyId << syncIndex);

  std::string temp = ksid + "-" + surplusKeyId + "-" + std::to_string(syncIndex);
  auto itSchedule = m_scheduledChecks.find(temp);
  if(itSchedule!=m_scheduledChecks.end())
    m_scheduledChecks.erase(itSchedule);

  auto it = m_associations004.find(ksid);
  if(it == m_associations004.end()){ //Key stream association does not exists
    NS_LOG_DEBUG(this << "unkwnon ksid " << ksid);
    return;
  }

  if(surplusKeyId.empty())
  { //Remove key stream
    m_associations004.erase(it);
  }else{
    std::string preservedKeyString;
    uint32_t presentKeyMaterial {0};
    //Remove keys to sync index. Trace consumed keys
    while(it->second.stre_buffer->GetNextIndex() && it->second.stre_buffer->GetNextIndex() < syncIndex)
    { 
      NS_LOG_FUNCTION(this << "emir1" << it->second.stre_buffer->GetNextIndex());
      Ptr<QKDKey> key = it->second.stre_buffer->GetStreamKey();
      presentKeyMaterial += key->GetSizeInBits();
      m_keyServedTrace(it->second.srcSaeId, key->GetId(), key->GetSizeInBits());
      m_keyConsumedLink( //Is always p2p link now for 004
        it->second.srcNodeId, //Source
        it->second.dstNodeId, //Destination
        //{ksid + key->GetId()},  //Key ID should be combination of ksid+index!
        key->GetSizeInBits() //Size of key
      );

    }
    //Get remaining keys, and group them in one string
    while(true){
      Ptr<QKDKey> key = it->second.stre_buffer->GetStreamKey();
      if(key)
        preservedKeyString += key->GetKeyString();
      else
        break;

    }
    if(!preservedKeyString.empty()){
      Ptr<QBuffer> qBuffer = GetQBuffer(GetController()->GetRoute(it->second.dstSaeId).GetDestinationKmNodeId());
      if(qBuffer){
        NS_LOG_FUNCTION(this << "preserved key material" << preservedKeyString.size());
        Ptr<QKDEncryptor> encryptor = Create<QKDEncryptor>(64); //64 bits long key IDs. Collisions->0
        std::string hashInput {surplusKeyId + ksid}; //HASH input for key id
        NS_ASSERT(!hashInput.empty());

        uint32_t blockSize {qBuffer->GetKeySize()/8}, blockNum {0}; //Current default key size for connection
        while(!preservedKeyString.empty()){
          std::string keyValueTemp {preservedKeyString};
          if(preservedKeyString.size() >= blockSize)
            keyValueTemp = preservedKeyString.substr(0, blockSize); //Take portion of the QKD-key value for KMA-key
          std::string completeHashInput = hashInput + std::to_string(blockNum++); //Complete HASH input
          std::string blockKeyId {encryptor->SHA1(completeHashInput)}; //Generate KMA-key ID based on the HASH output
          NS_LOG_FUNCTION(this << "store key " << blockKeyId << keyValueTemp);
          Ptr<QKDKey> tempKey = Create<QKDKey>(blockKeyId, keyValueTemp);
          qBuffer->StoreKey(tempKey); //Store KMA-key in QKD buffer
          preservedKeyString.erase(0, blockSize); //Update QKD-key value
        }

      }else
        NS_FATAL_ERROR(this << "unknown q-buffer");

    }
    m_associations004.erase(it);

  }

}

void
QKDKeyManagerSystemApplication::ProcessKMSCloseResponse(HTTPMessage headerIn, Ptr<Socket> socket)
{
  NS_LOG_FUNCTION(this);
  std::string payload = headerIn.GetMessageBodyString();
  nlohmann::json jcloseResponse;
  try{
    jcloseResponse = nlohmann::json::parse(payload);
  }catch(...){
    NS_FATAL_ERROR(this << "json parse error");
  }

  Ipv4Address dstKms { ReadUri(headerIn.GetRequestUri())[0].c_str() };
  auto it = m_httpRequestsQueryKMS.find(dstKms);
  if(it == m_httpRequestsQueryKMS.end()){
    NS_LOG_ERROR(this << "unable to map response; query empty");
    return;

  }
  std::string ksid { ReadUri(headerIn.GetRequestUri())[5].c_str() };
  auto a = m_associations004.find(ksid);
  if(a == m_associations004.end()){
    NS_LOG_DEBUG(this << "unknown ksid " << ksid);
    return;

  }
  if(headerIn.GetStatus() == HTTPMessage::NotAcceptable){ //Remove key stream. Trace discarded key material
    //must record key consumed
    uint32_t presentKeyMaterial {0};
    while(true){
      Ptr<QKDKey> key {a->second.stre_buffer->GetStreamKey()};
      if(key){
        presentKeyMaterial += key->GetSizeInBits();
        m_keyServedTrace(a->second.srcSaeId, key->GetId(), key->GetSizeInBits());
        m_keyConsumedLink(a->second.srcNodeId, a->second.dstNodeId, key->GetSizeInBits());
      }else
        break;

    }
    m_associations004.erase(a); //Remove key stream.

  }else if(headerIn.GetStatus() == HTTPMessage::Ok){ //Perserve key material if any. Remove key stream. Trace discarded key material
    uint32_t peerSyncIndex {0}, localSyncIndex {it->second[0].sync_index};
    if(jcloseResponse.contains("sync_index")){
      peerSyncIndex = jcloseResponse["sync_index"];
      if(peerSyncIndex > localSyncIndex)
        localSyncIndex = peerSyncIndex;

      ReleaseAssociation(it->second[0].ksid, it->second[0].surplus_key_ID, localSyncIndex);

    }else{
      //must record key consumed
      //must record key consumed
      uint32_t presentKeyMaterial {0};
      while(true){
        Ptr<QKDKey> key {a->second.stre_buffer->GetStreamKey()};
        if(key){
          NS_LOG_FUNCTION(this << key->GetId());
          presentKeyMaterial += key->GetSizeInBits();
          m_keyServedTrace(a->second.srcSaeId, key->GetId(), key->GetSizeInBits());
          m_keyConsumedLink(a->second.srcNodeId, a->second.dstNodeId, key->GetSizeInBits());
        }else
          break;

      }
      m_associations004.erase(a);

    }

  }else
    NS_FATAL_ERROR(this << "unknown status code" << headerIn.GetStatus());

  HttpKMSCompleteQuery(dstKms);

}

/**
 * ********************************************************************************************

 *        HTTP handling

 * ********************************************************************************************
 */

void
QKDKeyManagerSystemApplication::HttpKMSAddQuery(Ipv4Address dstKms, HttpQuery request)
{
    NS_LOG_FUNCTION( this << dstKms);
    auto it = m_httpRequestsQueryKMS.find(dstKms);
    if(it != m_httpRequestsQueryKMS.end())
        it->second.push_back(request);
    else
        m_httpRequestsQueryKMS.insert(std::make_pair(dstKms, std::vector<HttpQuery> {request}));
}

void
QKDKeyManagerSystemApplication::HttpKMSCompleteQuery(Ipv4Address dstKms)
{
    NS_LOG_FUNCTION( this );
    auto it = m_httpRequestsQueryKMS.find(dstKms);
    if(it != m_httpRequestsQueryKMS.end())
    {
        if(!it->second.empty())
        {
            it->second.erase(it->second.begin());
        }else{
            NS_FATAL_ERROR( this << "HTTP query for this KMS is empty!");
        }
    }else{
        NS_FATAL_ERROR( this << "HTTP query to destination KMS does not exist!" );
    }
}

QKDKeyManagerSystemApplication::RequestType
QKDKeyManagerSystemApplication::HttpQueryMethod(Ipv4Address dstKms)
{
    NS_LOG_FUNCTION( this );
    QKDKeyManagerSystemApplication::RequestType methodType;
    auto it = m_httpRequestsQueryKMS.find(dstKms);
    if(it!=m_httpRequestsQueryKMS.end())
        methodType = it->second.begin()->method_type;
    else
        NS_FATAL_ERROR( this << "HTTP response cannot be mapped: HTTP query is empty!" );
    return methodType;
}

void
QKDKeyManagerSystemApplication::Http004AppQuery( std::string saeId, Ptr<Socket> socket )
{
  NS_LOG_FUNCTION( this << saeId << socket );
  m_http004App.insert(std::make_pair(saeId, socket));
}

void
QKDKeyManagerSystemApplication::Http004AppQueryComplete(std::string saeId)
{
  NS_LOG_FUNCTION( this << saeId );
  //Must use equal_range
  std::pair<std::multimap<std::string, Ptr<Socket> >::iterator, std::multimap<std::string, Ptr<Socket> >::iterator > ret;
  ret = m_http004App.equal_range(saeId);

  if(ret.first == ret.second)
    NS_FATAL_ERROR( this << "Query is empty" );

  std::multimap<std::string, Ptr<Socket> >::iterator it = ret.first;
  m_http004App.erase(it);

}

Ptr<Socket>
QKDKeyManagerSystemApplication::GetSocketFromHttp004AppQuery(std::string saeId)
{
  NS_LOG_FUNCTION( this << saeId );

  std::pair<std::multimap<std::string, Ptr<Socket> >::iterator, std::multimap<std::string, Ptr<Socket> >::iterator > ret;
  ret = m_http004App.equal_range(saeId);
  if(ret.first == ret.second)
    NS_FATAL_ERROR( this << "sae query is not registered" );
  auto it = ret.first;

  NS_LOG_FUNCTION( this << saeId << it->second);
  return it->second;

}


void
QKDKeyManagerSystemApplication::HttpProxyRequestAdd(HttpQuery query)
{
  NS_LOG_FUNCTION(this << query.req_id);
  m_httpProxyRequests.insert( std::make_pair(query.req_id, query) );
}

QKDKeyManagerSystemApplication::HttpQuery
QKDKeyManagerSystemApplication::GetProxyQuery(std::string reqId)
{
  NS_LOG_FUNCTION(this << reqId);
  HttpQuery query;
  auto it = m_httpProxyRequests.find(reqId);
  if(it == m_httpProxyRequests.end()){
    NS_FATAL_ERROR(this << "Unknown proxy request ID:" << reqId << "\tMapping of response failed!");
    //NS_LOG_DEBUG(this << "Unknown proxy request ID:" << reqId << "\tMapping of response failed!");
  } else
      query = it->second;

  return query;
}

void
QKDKeyManagerSystemApplication::RemoveProxyQuery(std::string reqId)
{
  NS_LOG_FUNCTION(this << reqId);
  auto it = m_httpProxyRequests.find(reqId);
  if(it == m_httpProxyRequests.end()){
    NS_FATAL_ERROR(this << "Unknown proxy request ID:" << reqId << "\tRemove failed!");
    //NS_LOG_DEBUG(this << "Unknown proxy request ID:" << reqId << "\tRemove failed!");

  } else
    m_httpProxyRequests.erase(it);

}


Ipv4Address
QKDKeyManagerSystemApplication::GetDestinationKmsAddress(Ptr<Socket> socket)
{
  NS_LOG_FUNCTION( this );
  Ipv4Address dstKMSAddress;

  std::map<Ipv4Address, std::pair<Ptr<Socket>, Ptr<Socket> > >::iterator it;
  for(it = m_socketPairsKMS.begin(); it != m_socketPairsKMS.end(); ++it)
  {
    if((it->second).first == socket) {
      dstKMSAddress = it->first;
      break;
    }
  }

  return dstKMSAddress;
}

uint32_t
QKDKeyManagerSystemApplication::GetMaxKeyPerRequest(){
  return m_maxKeyPerRequest;
}

QKDKeyManagerSystemApplication::RequestType
QKDKeyManagerSystemApplication::FetchRequestType(std::string s)
{

  NS_LOG_FUNCTION(this << s );

  RequestType output;

  if(s == "status"){

      return ETSI_QKD_014_GET_STATUS;

  } else if(s == "enc_keys") {

      return ETSI_QKD_014_GET_KEY;

  } else if(s == "dec_keys"){

      return ETSI_QKD_014_GET_KEY_WITH_KEY_IDS;

  } else if(s == "open_connect"){

      return ETSI_QKD_004_OPEN_CONNECT;

  } else if(s == "get_key") {

      return ETSI_QKD_004_GET_KEY;

  } else if(s == "close") {

      return ETSI_QKD_004_CLOSE;

  } else if(s == "new_app") {

      return NEW_APP;

  } else if(s == "register") {

      return REGISTER;

  } else if(s == "fill") {

      return FILL;

  } else if(s == "store_key") {

      return STORE_KEY;

  } else if(s == "skey_create") {

    return TRANSFORM_KEYS;

  } else if(s == "close_kms") {

    return ETSI_QKD_004_KMS_CLOSE;

  } else if(s == "relay") {

    return RELAY_KEYS;

  } 
    else if(s == "relay_assist") {
    return RELAY_ASSIST;
  }
  else if(s == "relay_winner_recommend") {
    return RELAY_WINNER_RECOMMEND;
  }
  else if(s == "relay_path_borrow") {
    return RELAY_PATH_BORROW;
  }
  else if(s == "relay_path_ack") {
    return RELAY_PATH_BORROW_ACK;
  }
  else if(s == "relay_path_probe") {
    return RELAY_PATH_PROBE;
  }
  else if(s == "relay_path_probe_ack") {
    return RELAY_PATH_PROBE_ACK;
  }
  
  else {

      NS_FATAL_ERROR(this << "Unknown Type: " << s);
  }

  return output;
}


void
QKDKeyManagerSystemApplication::EstablishKMLinkSockets(Ipv4Address remoteKmAddress)
{
  NS_LOG_FUNCTION(this << "Create sink socket to listen requests exchanged between KMSs!");

  InetSocketAddress sinkAddress = InetSocketAddress(m_local, 8080);
  Ptr<Socket> sinkSocket = Socket::CreateSocket(GetNode(), m_tid);
  sinkSocket->Bind(sinkAddress);
  sinkSocket->Listen();
  //sinkSocket->ShutdownSend();
  sinkSocket->SetRecvCallback(MakeCallback(&QKDKeyManagerSystemApplication::HandleReadKMSs, this));
  sinkSocket->SetAcceptCallback(
    MakeNullCallback<bool, Ptr<Socket>, const Address &>(),
    MakeCallback(&QKDKeyManagerSystemApplication::HandleAcceptKMSs, this)
  );
  sinkSocket->SetCloseCallbacks(
    MakeCallback(&QKDKeyManagerSystemApplication::HandlePeerCloseKMSs, this),
    MakeCallback(&QKDKeyManagerSystemApplication::HandlePeerErrorKMSs, this)
  );

  //Store this socket for further use. Later we will create the send socket as well
  Ptr<Socket> sendSocket = 0;
  m_socketPairsKMS.insert(
    std::make_pair(
      remoteKmAddress,
      std::make_pair(sinkSocket, sendSocket)
    )
  );

}


nlohmann::json
QKDKeyManagerSystemApplication::Check014GetKeyRequest(
  uint32_t number,
  uint32_t size,
  Ptr<SBuffer> buffer
)
{
  NS_LOG_FUNCTION(this << number << size << GetMaxKeyPerRequest() << m_maxKeySize << m_minKeySize << size % 8);

  NS_LOG_FUNCTION(this <<(number > GetMaxKeyPerRequest()));
  NS_LOG_FUNCTION(this <<(number <= 0));
  NS_LOG_FUNCTION(this <<(size > m_maxKeySize));
  NS_LOG_FUNCTION(this <<(size < m_minKeySize));
  NS_LOG_FUNCTION(this <<(size % 8));

  nlohmann::json jError;
  if( //Validation check
    number > GetMaxKeyPerRequest() ||
    number <= 0 ||
    size > m_maxKeySize ||
    size < m_minKeySize ||
    size % 8
  ){
    jError["message"] = std::string {"requested parameters do not adhere to KM rules"};
    if(number > GetMaxKeyPerRequest()){
      std::string msgDetail = "requested number of keys(" + std::to_string(number) + ") is higher then a maximum number of keys(" + std::to_string(GetMaxKeyPerRequest()) + ") per request allowed by KMS";
      jError["details"].push_back({{"number_unsupported", msgDetail}});

    }else if(number <= 0){
      std::string msgDetail = "requested number of keys can not be lower or equal to zero";
      jError["details"].push_back({{"number_unsupported", msgDetail}});
    }

    if(size > m_maxKeySize){
      std::string msgDetail = "requested size of keys(" + std::to_string(size) + ") is higher then a maximum size of key(" + std::to_string(m_maxKeySize) + ") that KMS can deliver";
      jError["details"].push_back({{"size_unsupported", msgDetail}});

    }else if(size < m_minKeySize){
      std::string msgDetail = "requested size of keys(" + std::to_string(size) + ") is lower then a minimum size of key(" + std::to_string(m_minKeySize) + ") that KMS can deliver";
      jError["details"].push_back({{"size_unsupported", msgDetail}});

    }else if(size % 8){
      std::string msgDetail = "size shall be a multiple of 8";
      jError["details"].push_back({{"size_unsupported", msgDetail}});
    }


  /*}else{ //Others - ability to serve
    uint32_t availableKeyBits = buffer->GetSBitCount();
    NS_LOG_FUNCTION(this << "\nTarget key size: " << size << "\nTarget number: " << number
                         << "\nRequired amount of key material: " << size*number
                         << "\nAmount of key material in s-buffer(READY): " << availableKeyBits);
    if(size*number > availableKeyBits) //Check if there is enough key material!
      jError = {{"message", "insufficient amount of key material"}};
  }*/
    }else{ //Others - ability to serve
    const uint32_t requiredBits = size * number;
    const uint32_t availableReadyBits = buffer->GetSBitCount();
    const uint32_t availableBits = buffer->GetBitCount();
    const uint32_t sMax = buffer->GetMmax();
    const uint32_t sType = static_cast<uint32_t>(buffer->GetType());
    const uint32_t deficitBits =
        (requiredBits > availableReadyBits) ? (requiredBits - availableReadyBits) : 0u;

    NS_LOG_UNCOND("[A15-ENC-CHECK] t=" << Simulator::Now().GetSeconds()
                  << " kms=" << GetNode()->GetId()
                  << " requiredBits=" << requiredBits
                  << " number=" << number
                  << " sizeBits=" << size
                  << " availableReadyBits=" << availableReadyBits
                  << " availableBits=" << availableBits
                  << " sMax=" << sMax
                  << " sType=" << sType
                  << " deficitBits=" << deficitBits);

    if (requiredBits > availableReadyBits)
    {
      NS_LOG_UNCOND("[A15-ENC-CHECK-FAIL] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " reason=insufficient_amount_of_key_material"
                    << " requiredBits=" << requiredBits
                    << " availableReadyBits=" << availableReadyBits
                    << " deficitBits=" << deficitBits);

      jError = {{"message", "insufficient amount of key material"}};
    }
    else
    {
      NS_LOG_UNCOND("[A15-ENC-CHECK-OK] t=" << Simulator::Now().GetSeconds()
                    << " kms=" << GetNode()->GetId()
                    << " requiredBits=" << requiredBits
                    << " availableReadyBits=" << availableReadyBits);
    }
  }

  return jError;
}


nlohmann::json
QKDKeyManagerSystemApplication::CreateKeyContainer(std::vector<Ptr<QKDKey>> keys)
{
  NS_LOG_FUNCTION(this);
  nlohmann::json jkeys;
  for(uint32_t i = 0; i < keys.size(); i++){
    if(keys[i])
    {
      // Convert to bytes
      std::string byteKey = keys[i]->ConsumeKeyString();
      // Convert to Base64 for JSON storage
      std::string encodedKey = m_encryptor->Base64Encode(byteKey); 
      NS_LOG_FUNCTION(this << "KEY" << i+1 << keys[i]->GetId() << encodedKey << "\n");
      jkeys["keys"].push_back({ {"key_ID", keys[i]->GetId()}, {"key", encodedKey} });
    }

  }
  return jkeys;

}

/**
 * ********************************************************************************************

 *        KMS 004 Association operations, monitoring

 * ********************************************************************************************
 */

  std::string
  QKDKeyManagerSystemApplication::GenerateUUID()
  {
    NS_LOG_FUNCTION(this);
    std::string output;
    UUID ksidRaw = UUID::Sequential();
    output = ksidRaw.string();
    NS_LOG_FUNCTION(this << output);
    return output;
  }

void
QKDKeyManagerSystemApplication::CheckEtsi004Association(std::string ksid)
{
  NS_LOG_FUNCTION(this << ksid);

  auto itSchedule = m_scheduledChecks.find(ksid);
  if(itSchedule!=m_scheduledChecks.end())
    m_scheduledChecks.erase(itSchedule);

  auto it = m_associations004.find(ksid);
  if(it == m_associations004.end()){
    NS_LOG_DEBUG(this << "unknown ksid" << ksid);
    return; 
  }

  if(it->second.peerRegistered &&(it->second).stre_buffer->GetStreamKeyCount() < 2)
  { 
    //Check
    Ptr<QBuffer> qBuffer = GetQBuffer(it->second.dstNodeId);
    uint32_t availableKeys = qBuffer->GetBitCount();
    uint32_t availableKeyChunks = std::floor(availableKeys / it->second.qos.chunkSize);

    NS_LOG_FUNCTION(this << availableKeys << it->second.qos.chunkSize << availableKeyChunks);

    if(availableKeyChunks >= 6){
      NS_LOG_FUNCTION(this << "Fill only 6 keys at time!");
      availableKeyChunks = 6; 
    } else if(availableKeyChunks >= 2){
      NS_LOG_FUNCTION(this << "Fill with available amount - 1!");
      availableKeyChunks--; 
    } else if(availableKeyChunks == 0){
      NS_LOG_FUNCTION(this << "Shedule new attempt!");
      ScheduleCheckEtsi004Association(Time("2s"), "CheckEtsi004Association", ksid); 
      return;
    }
    Fill(it->second.dstNodeId, ksid, availableKeyChunks*it->second.qos.chunkSize); //Starts reservation of keys for the association

  }else if(!it->second.peerRegistered)
    NS_LOG_ERROR(this << "peer not registered " << ksid);

}

void
QKDKeyManagerSystemApplication::ReadJsonQos(
  QKDKeyManagerSystemApplication::QoS &inQos,
  nlohmann::json jOpenConnectRequest)
{

  if(jOpenConnectRequest.contains("QoS")) { //Only Key_chunk_size from the QoS perspective supported!

    if(jOpenConnectRequest["QoS"].contains("Key_chunk_size"))
      inQos.chunkSize = jOpenConnectRequest["QoS"]["Key_chunk_size"];

  }
  NS_ASSERT(inQos.chunkSize >= 0);
}

std::vector<std::string>
QKDKeyManagerSystemApplication::ReadUri(std::string s)
{
  NS_LOG_FUNCTION(this);

  std::string delimiter {"/"}, token;
  size_t pos = 0;
  std::vector<std::string> uriParams;
  while((pos = s.find(delimiter)) != std::string::npos){
    token = s.substr(0, pos);
    if(!token.empty())
      uriParams.push_back(token);

    s.erase(0, pos + delimiter.length());

  }
  if(!s.empty())
    uriParams.push_back(s);

  return uriParams;
}

std::string
QKDKeyManagerSystemApplication::CreateKeyStreamSession(
  std::string srcSaeId, 
  std::string dstSaeId,
  QKDKeyManagerSystemApplication::QoS inQos,
  std::string ksid
){
    NS_LOG_FUNCTION(this << srcSaeId << dstSaeId << ksid);

    Ptr<SBuffer> SBufferStream = CreateObject<SBuffer>(SBuffer::STREAM_SBUFFER, inQos.chunkSize); 
    SBufferStream->Initialize();  
    SBufferStream->SetDescription ("(STREAM)"); 
    SBufferStream->SetIndex( m_qbuffersVector.size() ); 
    uint32_t dstNodeId = GetController()->GetRoute(dstSaeId).GetDestinationKmNodeId();
    m_qbuffersVector.push_back(SBufferStream);
    m_qbuffers.insert(std::make_pair(dstNodeId, SBufferStream) );

    Ptr<QKDKeyManagerSystemApplication> kms;
    uint32_t applicationIndex = 0;
    for(uint32_t i = 0; i < GetNode()->GetNApplications(); ++i)
    {
        kms = GetNode()->GetApplication(i)->GetObject <QKDKeyManagerSystemApplication>();
        applicationIndex = i;
        if(kms) break;
    }
    SBufferStream->SetSrcKMSApplicationIndex(applicationIndex);

    //CREATE QKD GRAPH
    QKDGraphManager *QKDGraphManager = QKDGraphManager::getInstance();    
    uint32_t srcNodeId = GetNode()->GetId();
    std::string graphTitle = "SBUFFER (STREAM): " + std::to_string(srcNodeId) + "-SAE(" + srcSaeId + ") - " + std::to_string(dstNodeId) + "-SAE(" + dstSaeId + ")" ;

    Ptr<Node> dstNode = NodeList::GetNode(dstNodeId);

    QKDGraphManager->CreateGraphForBuffer(
      GetNode(), 
      dstNode,
      SBufferStream->GetIndex(), 
      SBufferStream->GetSrcKMSApplicationIndex(), 
      graphTitle, 
      "png",
      SBufferStream
    );     

    QKDKeyManagerSystemApplication::Association004 newKeyStreamSession{
      srcSaeId,
      dstSaeId,
      GetNode()->GetId(),
      dstNodeId,
      GetController()->GetRoute(dstSaeId).GetDestinationKmsAddress(),
      inQos,
      true, //registered
      SBufferStream
    };
    if(ksid.empty()){
        ksid = GenerateUUID();
        newKeyStreamSession.peerRegistered = false;
    }

    m_associations004.insert(std::make_pair(ksid, newKeyStreamSession));

    return ksid;
}

std::string
QKDKeyManagerSystemApplication::GenerateRandomString(const int len, const uint32_t seed){
    std::string tmp_s;
    static const char alphanum[] =
        "0123456789"
        "ABCDEFGHIJKLMNOPQRSTUVWXYZ"
        "abcdefghijklmnopqrstuvwxyz";
    //if(seed == 0)
    //    srand( m_kms_key_id );
    //else
    //    srand( seed );
    for(int i = 0; i < len; ++i){
        tmp_s += alphanum[rand() %(sizeof(alphanum) - 1)];
    }
    return tmp_s;
}

} // Namespace ns3
