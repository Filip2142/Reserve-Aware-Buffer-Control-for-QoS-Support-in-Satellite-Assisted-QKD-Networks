/*
 * Copyright(c) 2020 DOTFEESA www.tk.etf.unsa.ba
 *
 * SPDX-License-Identifier: GPL-2.0-only
 *
 *
 *
 * Author:  Emir Dervisevic <emir.dervisevic@etf.unsa.ba>
 *          Miralem Mehic <miralem.mehic@ieee.org>
 */
#ifndef QKD_KEY_MANAGER_SYSTEM_APPLICATION_H
#define QKD_KEY_MANAGER_SYSTEM_APPLICATION_H

#include "ns3/address.h"
#include "ns3/application.h"
#include "ns3/event-id.h"
#include "ns3/ptr.h"
#include "ns3/data-rate.h"
#include "ns3/traced-callback.h"
#include "ns3/random-variable-stream.h"
#include "ns3/inet-socket-address.h"
#include "ns3/qkd-graph.h"
#include "ns3/q-buffer.h"
#include "ns3/s-buffer.h"
#include "ns3/qkd-control.h"
#include "ns3/qkd-encryptor.h"
//#include "ns3/qcen-control.h"
#include "ns3/qkd-location-register.h"
#include "ns3/qkd-location-register-entry.h"
#include "ns3/qkd-graph-manager.h"
#include "qkd-kms-queue-logic.h"
#include "http.h"
#include "json.h"
#include <unordered_map>
#include <set>
#include "ns3/uuid.h"

#include <iostream>
#include <sstream>
#include <unistd.h>
#include <sstream>
#include <string>
#include <regex>
#include <vector>
#include <map>


namespace ns3 {

class Address;
class Socket;
class QKDLocationRegisterEntry;
class QKDControl;
class QCenController;

/**
 * @ingroup applications
 * @class QKD QKDKeyManagerSystemApplication
 * @brief QKD QKDKeyManagerSystemApplication is a class used to
 * serve requests for cryptographic keys from user's applications.
 *
 * @note QKDNetSim implements Key Management System(KMS) as an
 * application that listens on TCP port 80. The KMS can be installed
 * on any node but the QKD post-processing application expects the
 * existence of a local KMS application on the same nodes where the
 * post-processing application is implemented. The local KMS is
 * contacted to add the keys to the QKD buffer and is contacted
 * during the operation of the QKD application to retrieve the keys
 * from the QKD buffer as described in the following section.
 * Communication between KMS systems installed on different nodes
 * is under construction and will be based on the ETSI QKD 004 standard.
 * The KMS application tracks REST-full design serving status and
 * key retrieval requests from QKD applications.
 * The KMS follows HTTP 1.1 specification including Request-URI
 * for mapping of request-response values. More details available at
 * https://www.w3.org/Protocols/rfc2616/rfc2616-sec5.html
 */
class QKDKeyManagerSystemApplication : public Application
{
public:

  uint32_t m_relayHardFloorBits = 20000;

  enum class RelayPathStageResult : uint8_t
  {
    NONE = 0,
    SUCCESS = 1,
    PARTIAL = 2,
    FAIL = 3
  };

  /**
   * @brief Request types
   */
  enum RequestType
  {
    EMPTY = -1,
    ETSI_QKD_014_GET_STATUS = 0,              ///< Integer equivalent = 0.
    ETSI_QKD_014_GET_KEY = 1,                 ///< Integer equivalent = 1.
    ETSI_QKD_014_GET_KEY_WITH_KEY_IDS = 2,    ///< Integer equivalent = 2.
    ETSI_QKD_004_OPEN_CONNECT = 3,
    ETSI_QKD_004_GET_KEY = 4,
    ETSI_QKD_004_CLOSE = 5,
    NEW_APP = 6,
    REGISTER = 7,
    FILL = 8,
    STORE_KEY = 9, //Store postprocessing keys
    TRANSFORM_KEYS = 10, //Transform(merge, split) QKD keys
    ETSI_QKD_004_KMS_CLOSE = 11,
    RELAY_KEYS = 12,
    RELAY_ASSIST = 13,
    RELAY_WINNER_RECOMMEND = 14,
    RELAY_PATH_BORROW = 15,
    RELAY_PATH_BORROW_ACK = 16,
    RELAY_PATH_PROBE = 17,
    RELAY_PATH_PROBE_ACK = 18
  };

  void ProcessRelayAssistRequest(HTTPMessage headerIn, Ptr<Socket> socket);
  void ProcessRelayAssistResponse(HTTPMessage headerIn, Ipv4Address from);
  /*void SendRelayAssistRequest(uint32_t nextHop,
                              uint32_t relayDstKmNodeId,
                              uint32_t requestedBits);*/
    void SendRelayAssistRequest(uint32_t nextHop,
                            uint32_t relayDstKmNodeId,
                            uint32_t requestedBits,
                            bool preposition = false);

    struct SourceRelayWinnerHint
  {
    bool valid = false;
    uint32_t winnerDstKmNodeId = 0;
    uint64_t epochId = 0;
    double validUntilSec = 0.0;
    bool strictMode = true;

    // V1 / MVP:
    // path-consistent seed pulse for downstream ticket/txn continuation
    uint32_t seedPulseBits = 0;
  };

  void ProcessSourceWinnerRecommendationRequest(HTTPMessage headerIn, Ptr<Socket> socket);
  void SendSourceWinnerRecommendation(uint32_t winnerDstKmNodeId,
                                    uint64_t epochId,
                                    double validUntilSec,
                                    bool strictMode,
                                    uint32_t seedPulseBits);

  void ForwardSourceWinnerRecommendation(uint32_t winnerDstKmNodeId,
                                        uint64_t epochId,
                                        double validUntilSec,
                                        bool strictMode,
                                        uint32_t seedPulseBits);

  uint64_t AllocateRelayPathTxnId();

  void SendRelayPathBorrowRequest(uint32_t nextHop,
                                  uint32_t relayDstKmNodeId,
                                  uint32_t requestedBits,
                                  uint64_t txId,
                                  uint32_t originKmNodeId);

  void ProcessRelayPathBorrowRequest(HTTPMessage headerIn, Ptr<Socket> socket);

  void SendRelayPathBorrowAck(uint32_t upstreamHop,
                              uint32_t relayDstKmNodeId,
                              uint64_t txId,
                              uint32_t originKmNodeId,
                              uint32_t committedBits,
                              bool success,
                              const std::string& reason);

    void ProcessRelayPathBorrowAckRequest(HTTPMessage headerIn, Ptr<Socket> socket);

  uint64_t AllocateSourcePathProbeId();

  void SendRelayPathProbeRequest(uint32_t nextHop,
                                 uint32_t relayDstKmNodeId,
                                 uint32_t requestedBits,
                                 uint64_t probeId,
                                 uint32_t originKmNodeId,
                                 uint32_t feasibleBitsSoFar,
                                 uint32_t checkedHopCount);

  void ProcessRelayPathProbeRequest(HTTPMessage headerIn, Ptr<Socket> socket);

  void SendRelayPathProbeAck(uint32_t upstreamHop,
                             uint32_t relayDstKmNodeId,
                             uint64_t probeId,
                             uint32_t originKmNodeId,
                             bool safe,
                             uint32_t feasibleBits,
                             uint32_t checkedHopCount,
                             const std::string& reason);

  void ProcessRelayPathProbeAckRequest(HTTPMessage headerIn, Ptr<Socket> socket);

  void ScheduleSourceWinnerRecommendation();
  void StartSourcePathProbeRound();
  void FinalizeSourcePathProbeRound(uint64_t roundId);
  std::vector<uint32_t> SelectSourceProbeCandidates() const;
  uint32_t SelectSourceRecommendedRelayWinner();
  double GetSourceGlobalWinnerScore(uint32_t relayDstKmNodeId) const;
  uint32_t GetSourceProbeRequestedBits(uint32_t relayDstKmNodeId);
  uint32_t ComputeLocalProbeFeasibleBits(uint32_t nextHop,
                                         uint32_t requestedBits,
                                         std::string& reason);

  double GetSourcePathFeasibilityFactor(uint32_t relayDstKmNodeId) const;

  void UpdateSourcePathFeedback(uint32_t relayDstKmNodeId,
                                bool success,
                                uint32_t committedBits,
                                uint64_t txId,
                                const std::string& reason);

  bool HasValidSourceWinnerHint() const;
  uint32_t GetRecommendedRelayWinnerForNextHop(uint32_t nextHop) const;
  bool IsRecommendedRelayWinnerEligibleForNextHop(uint32_t winnerDstKmNodeId,
                                                  uint32_t nextHop) const;

  //std::map<uint32_t, bool> m_relayOwnerAssistPendingByNextHop;

  /*struct PendingRelayOwnerAssist
  {
    bool armed = false;
    uint32_t relayDstKmNodeId = 0;
    uint32_t requestedBits = 0;
    uint32_t grantedBits = 0;
  };*/

  struct PendingRelayOwnerAssist
  {
    bool armed = false;
    bool preposition = false;
    uint32_t relayDstKmNodeId = 0;
    uint32_t requestedBits = 0;
    uint32_t grantedBits = 0;
  };

  std::map<uint32_t, PendingRelayOwnerAssist> m_relayOwnerAssistPendingByNextHop;

              

  /**
   * @brief Get the type ID
   * @return the object TypeId
   */
  static TypeId GetTypeId();

  /**
   * @brief QKDKeyManagerSystemApplication constructor
   */
  QKDKeyManagerSystemApplication();

  /**
   * @brief QKDKeyManagerSystemApplication destructor
   */
  ~QKDKeyManagerSystemApplication() override;

  /**
   * @brief Get sink socket
   * @return pointer to the sink socket
   */
  Ptr<Socket> GetSocket() const;

  //void PrepareOutput(std::string key, uint32_t value); @toDo ? not used

  /**
   * @brief Set sink socket
   * @param type socket type
   * @param socket pointer to socket to be set
   */
  void SetSocket(std::string type, Ptr<Socket> socket);

  /**
   * @brief Get the total amount of bytes received
   * @return the total bytes received in this sink app
   */
  uint32_t GetTotalRx() const;


  /**
  *   @brief Get maximum number of keys per request(ETSI QKD 014)
  *   @return uint32_t maximum number of keys per request
  */
  uint32_t GetMaxKeyPerRequest();

  /**
   * @brief Set node
   * @param n node to be set
   */
  void SetNode(Ptr<Node> n){
    m_node = n;
  }

  /**
   * @brief Get node
   * @return pointer to node
   */
  Ptr<Node> GetNode(){
    return m_node;
  }

  Ptr<Node> GetNode() const{
    return m_node;
  }

  /**
   * @brief Set key manager ID
   * @param id UUID ID
   */
  void  SetId(UUID id){
    m_km_id = id.string();
  }

  /**
   * @brief Set key manager ID
   * @param id string ID
   */
  void  SetId(std::string id){
    m_km_id = id;
  }

  /**
   * @brief Get key menager ID
   * @return string key manager ID
   */
  std::string GetId(){
    return m_km_id;
  }

  /**
   * @brief Set local address
   * @param Ipv4Address address
   */
  void SetAddress(Ipv4Address address) {
    m_local = address;
  }

  /**
   * @brief Get local address
   * @return return local address
   */
  Ipv4Address GetAddress() {
    return m_local;
  }

  /**
   * @brief Get address as string
   * @param address address
   * @return string address
   */
  std::string GetAddressString(Ipv4Address address);

  /**
   * @brief Set local port
   * @param uint32_t port
   */
  void SetPort(uint32_t port) {
    m_port = port;
  }

  /**
   * @brief Get local port
   * @return return local port
   */
  uint32_t GetPort() const 
  {
    return m_port;
  }

  /**
   * @brief Assign QKDN controller
   * @param controller pointer on QKDN controller
   */
  void  SetController(Ptr<QKDControl> controller);

  void  SetCenController(Ptr<QCenController> controller);

  void SetRelayFlowProfile(uint32_t relayDstKmNodeId,
                         uint32_t offeredRateBps,
                         uint32_t priority);

  void SetP2AppProfile(uint32_t relayDstKmNodeId,
                       const std::string& appId,
                       uint32_t offeredRateBps,
                       uint32_t priority);

  struct FillResult
  {
    uint32_t requestedBits = 0;
    uint32_t grantedBits = 0;

    uint32_t reserveUsedBelowThrBits = 0;
    uint32_t servedWhileBelowThrBits = 0;

    uint32_t nearFloorEvents = 0;
    uint32_t minRemainingAboveFloorBits = 0;
  };

  uint64_t GetRelayBorrowedBitsForDst(uint32_t relayDstKmNodeId) const;
  uint64_t GetRelayBelowThrBitsForDst(uint32_t relayDstKmNodeId) const;  // reserveUsedBelowThrBits
  uint64_t GetRelayServedWhileBelowThrBitsForDst(uint32_t relayDstKmNodeId) const;
  uint64_t GetRelayBorrowEventsForDst(uint32_t relayDstKmNodeId) const;

  uint64_t GetRelayFlowDebtBitsForDst(uint32_t relayDstKmNodeId) const;
  uint64_t GetRemoteRelayUrgencyBitsForDst(uint32_t relayDstKmNodeId) const;

  /**
   * @brief Get QKDN controller object
   * @return QKDN controller
   */
  Ptr<QKDControl> GetController();
  Ptr<QKDControl> GetController() const;

  Ptr<QCenController> GetCenController();
  Ptr<QCenController> GetCenController() const;

  /**
   * @brief Check the QKD link state to given destination.
   * @param dstKmNodeId The destination KM node identifier.
   *
   * @note Is used for centralized routing, to enable re-routing.
   */
  void UpdateLinkState(uint32_t dstKmNodeId);

  /**
   * @brief Create Q buffer shared with remote key manager node
   * @param dstId remote key manager node ID
   * @param bufferConf QKD buffer configuration
   */
  void CreateQBuffer(
    uint32_t dstId,
    Ptr<QBuffer> bufferConf
  );

  /**
   * @brief Set peer KM node address
   * @param dstKmNodeId peer KM node ID
   * @param dstKmAddress peer KM address
   *
   * It is called from qkd-control to register peer KM address.
   */
  void SetPeerKmAddress(uint32_t dstKmNodeId, Ipv4Address dstKmAddress);

  /**
   * @brief Get q-buffer established with remote key manager
   * @param remoteKmNodeId remote key manager node ID
   * @return Ptr on q-buffer
   */
  Ptr<QBuffer> GetQBuffer(uint32_t remoteKmNodeId, std::string type = "ns3::QBuffer");

  /**
   * @brief Registers a QKD module in key manager
   * @param dstId remote key manager node ID
   * @param moduleId local QKD module ID
   */
  void RegisterQKDModule(uint32_t dstId, std::string moduleId);

  /**
   * @brief Create sink socket to listen requests exchanged between KMSs
   * @param remoteKmAddress Ipv4 address of remote key manager
   */
  void EstablishKMLinkSockets(Ipv4Address remoteKmAddress);

  /**
   * @brief Get all QBuffers created on the KMS. Function used for plotting QKD Graphs
   */
  std::vector<Ptr<QBuffer> >  GetQBuffersVector(){
    return m_qbuffersVector;
  }

protected:

  void DoDispose() override;

private:
  //////////////
  bool     m_enableRelayFixedWinnerDebug = false;
  uint32_t m_relayFixedWinnerDst = 0;   // 0 = vypnuto

    // A11 pulse-assist:
  // guarded borrow may start already in a trigger band above qThr,
  // but only one pulse is allowed until the feeder QBuffer recovers.
  uint32_t m_relayBorrowTriggerBandBits = 0;   // 0 => auto A20 band (3 * RelayBorrowBatchCapBits)
  uint32_t m_relayBorrowRearmBandBits   = 0;   // 0 => use encDemand
  uint32_t m_relaySinglePulseCapBits    = 0;   // 0 => use encDemand

  // runtime state for one-shot emergency pulse per feeder nextHop
  std::map<uint32_t, bool>   m_relayPulseSpentByNextHop;
  std::map<uint32_t, double> m_lastRelayPulseSecByNextHop;


  bool m_enableEmergencyPulseBorrow = false;

  uint32_t m_relayEmergencyStreakMin = 2;   // A14.1: rescue až po N po sobě jdoucích emergency kontrolách
  std::map<uint32_t, uint32_t> m_relayEmergencyStreakByDst;

  bool     m_enableRelayPreventivePreposition = false;
  uint32_t m_relayPrepositionBandBits = 0;   // 0 => use one pulse width above protected headroom

    // A11:
  // true = for this feeder nextHop there is already a LOCAL_FILL request in flight.
  // Relay branches must not wake the same LOCAL feeder repeatedly until fill response arrives.
  std::map<uint32_t, bool> m_relayLocalFillPendingByNextHop;

  std::map<uint32_t, uint32_t> m_relayEmergencyCreditBitsByNextHop;


  // A12: controlled secondary sharing for non-winner relay flows
  bool     m_enableA12SecondaryRelayShare = false;
  uint32_t m_a12SecondaryShareBatchBits = 4096;
  double   m_a12SecondaryShareCooldownSec = 10.0;

  // one secondary-share action per feeder per cooldown window
  std::map<uint32_t, double> m_lastA12SecondaryShareSecByNextHop;

    struct PendingRelayBorrowFill
  {
    bool armed = false;

    uint32_t relayDstKmNodeId = 0;
    uint32_t nextHop = 0;

    uint32_t feederBitsBefore = 0;
    uint32_t feederReadyBitsBefore = 0;
    uint32_t encDemand = 0;
    uint32_t feederNeedBits = 0;

    uint32_t borrowBudgetBits = 0;
    uint32_t allocatedBorrowBits = 0;
    uint32_t grantedBorrowBits = 0;

    uint32_t reserveUsedBelowThrBits = 0;
    uint32_t servedWhileBelowThrBits = 0;
    uint32_t nearFloorEvents = 0;
    uint32_t minRemainingAboveFloorBits = 0;

    uint32_t qLevelBefore = 0;
    uint32_t qThrBits = 0;
    uint32_t relayFloorBits = 0;
    uint32_t qBorrowWindowBits = 0;
    uint32_t belowThrBeforeBits = 0;

    double armedAtSec = 0.0;
  };

  // One pending relay-feed borrow per feeder nextHop.
  // It is armed on Fill(..., RELAY_FEED) request and committed/cancelled
  // only after ProcessFillResponse().
  std::map<uint32_t, PendingRelayBorrowFill> m_pendingRelayBorrowFillByNextHop;

    // --- A6/A7/A8: stronger relay control ---
  bool     m_enableAsymmetryTrigger = false;
  double   m_relayAsymmetryMinDeficitFrac = 0.30;   // deficit / Mmax
  double   m_relayAsymmetryMinRatio = 1.25;         // myDef >= 1.25 * siblingMaxDef
  uint32_t m_relayAsymmetryMinGapBits = 0;          // 0 => auto = 2 * keySize

  double   m_relayRecentBorrowWindowSec = 1.0;      // window for recent dominance
  double   m_relayRecentBorrowShareCap  = 0.60;     // if branch already got >60% of borrow help
  double   m_relayDominantPenaltyFrac   = 0.20;     // dominant branch keeps only 20% of score

  double   m_relayFeederBorrowCooldownSec = 10.00;   // cooldown for shared feeder

  // runtime stats for recent borrow dominance
  std::map<uint32_t, uint64_t> m_recentBorrowBitsByDst;
  std::map<uint32_t, double>   m_recentBorrowWindowStartByNextHop;
  std::map<uint32_t, double>   m_lastFeederBorrowSec;


    struct RelayPathTicketState
  {
    uint32_t pulseBits = 0;
    uint32_t remainingBits = 0;
    double   validUntilSec = 0.0;
  };

  uint32_t PeekRelayPathTicketRemainingBits(uint32_t relayDstKmNodeId) const;
  void ArmRelayPathTicket(uint32_t relayDstKmNodeId,
                          uint32_t pulseBits,
                          double holdSec);
  void ConsumeRelayPathTicketBits(uint32_t relayDstKmNodeId,
                                  uint32_t usedBits);


  struct RelayPathTxnState
  {
    bool     active = false;
    uint32_t relayDstKmNodeId = 0;
    uint32_t pulseBits = 0;
    uint32_t holderKmNodeId = 0;
    uint32_t stageSeq = 0;

    // A20 message-based path transaction
    uint64_t txId = 0;
    uint32_t originKmNodeId = 0;
    uint32_t upstreamKmNodeId = 0;
    uint32_t downstreamKmNodeId = 0;
    bool waitingAck = false;

    uint32_t lastFromKmNodeId = 0;
    uint32_t lastToKmNodeId = 0;
    uint32_t requestedBits = 0;
    uint32_t committedBits = 0;
    RelayPathStageResult stageResult = RelayPathStageResult::NONE;

    double   startedSec = 0.0;
    double   validUntilSec = 0.0;
  };

  bool HasRelayPathTxn(uint32_t relayDstKmNodeId) const;
  bool IsRelayPathTxnHolder(uint32_t relayDstKmNodeId) const;
  void StartRelayPathTxn(uint32_t relayDstKmNodeId,
                      uint32_t pulseBits,
                      uint32_t holderKmNodeId,
                      double holdSec,
                      uint64_t txId = 0,
                      uint32_t originKmNodeId = 0,
                      uint32_t upstreamKmNodeId = 0,
                      uint32_t downstreamKmNodeId = 0);
  void RecordRelayPathTxnStage(uint32_t relayDstKmNodeId,
                              uint32_t fromKmNodeId,
                              uint32_t toKmNodeId,
                              uint32_t requestedBits,
                              uint32_t committedBits);
  void FinishRelayPathTxn(uint32_t relayDstKmNodeId,
                          const std::string& reason);


  bool HasAnyActiveRelayPathTxn() const;
  uint32_t GetAnyActiveRelayPathTxnDst() const;
  uint32_t GetActiveRelayPathTxnDstForNextHop(uint32_t nextHop) const;

  bool m_enableRelayPathTargetPropagation = false;
  std::map<uint32_t, RelayPathTicketState> m_relayPathTicketByDst;
  std::map<uint32_t, RelayPathTxnState>    m_relayPathTxnByDst;

  uint64_t m_relayPathTxnCounter = 0;

  // per-destination relay borrowing accounting for export to per_app_summary
  std::map<uint32_t, uint64_t> m_relayBorrowedBitsByDst;              // skutečně granted bits
  std::map<uint32_t, uint64_t> m_relayBelowThrBitsByDst;             // reserveUsedBelowThrBits
  std::map<uint32_t, uint64_t> m_relayServedWhileBelowThrBitsByDst;  // skutečně served while qBefore < Mthr
  std::map<uint32_t, uint64_t> m_relayBorrowEventsByDst;

    // local starvation memory per relay destination
  std::map<uint32_t, uint64_t> m_relayFlowDebtBits;

  // remote urgency learned from downstream RELAY responses
  std::map<uint32_t, uint64_t> m_remoteRelayUrgencyBitsByDst;
  std::map<uint32_t, double>   m_remoteRelayUrgencyLastUpdateSecByDst;

  uint32_t GetSiblingMaxDeficitBits(uint32_t relayDstKmNodeId,
                                    uint32_t nextHop) const;

  double GetRecentBorrowShare(uint32_t relayDstKmNodeId,
                              uint32_t nextHop) const;

  bool PassRelayFeederCooldown(uint32_t nextHop) const;

  bool PassAsymmetryTrigger(uint32_t relayDstKmNodeId,
                            uint32_t nextHop) const;

    void UpdateRelayFlowDebt(uint32_t relayDstKmNodeId);
  void ReduceRelayFlowDebt(uint32_t relayDstKmNodeId, uint32_t grantedBits);

  void UpdateRemoteRelayUrgency(uint32_t relayDstKmNodeId, uint64_t urgencyBits);
  uint64_t PeekRemoteRelayUrgencyBits(uint32_t relayDstKmNodeId) const;

    void NoteSuccessfulBorrow(uint32_t relayDstKmNodeId,
                            uint32_t nextHop,
                            uint32_t grantedBits);
  uint32_t PeekActiveBorrowWinnerForNextHop(uint32_t nextHop) const;

  void ActivateBorrowWinnerLease(uint32_t nextHop,
                                uint32_t relayDstKmNodeId);


  // Clean A18 ticket path:
  // one feeder-local borrow ticket per period, consumed by the first successful borrow request
  uint32_t PeekActiveRelayBorrowTicketForNextHop(uint32_t nextHop) const;
  uint32_t ArmRelayBorrowTicketForNextHop(uint32_t nextHop);
  void ConsumeRelayBorrowTicketForNextHop(uint32_t nextHop,
                                          uint32_t relayDstKmNodeId);
  /////////////////


  static uint32_t     nKMS;       //!< number of created KMSs - static value

  /**
   * @brief Get request type
   * @param s string from HTTP URI
   * @return request type
   */
  QKDKeyManagerSystemApplication::RequestType FetchRequestType(std::string s );

  /**
   * @brief Hashing for the Address class
   */
  struct AddressHash
  {
    /**
     * @brief operator()
     * @param x the address of which calculate the hash
     * @return the hash of x
     *
     * Should this method go in address.h?
     *
     * It calculates the hash taking the uint32_t hash value of the ipv4 address.
     * It works only for InetSocketAddresses(Ipv4 version)
     */
    size_t operator()(const Address &x) const
    {
      NS_ABORT_IF(!InetSocketAddress::IsMatchingType(x));
      InetSocketAddress a = InetSocketAddress::ConvertFrom(x);
      return std::hash<uint32_t>()(a.GetIpv4().Get());
    }
  };

  // inherited from Application base class.
  /**
   * @brief Start KMS Application
   */
  void StartApplication() override;    // Called at time specified by Start

  /**
   * @brief Stop KMS Application
   */
  void StopApplication() override;     // Called at time specified by Stop

  /**
   * @brief Send packet to the pair socket
   * @param socket receiving socket
   * @param packet packet to send
   */
  void SendToSocketPair(Ptr<Socket> socket, Ptr<Packet> packet);

  /**
   * @brief Send packet to the pair socket
   * @param socket receiving socket
   * @param packet packet to send
   */
  void SendToSocketPairKMS(Ptr<Socket> socket, Ptr<Packet> packet);

  /**
   * @brief Handle a packet received by the KMS application
   * @param socket the receiving socket
   */
  void HandleRead(Ptr<Socket> socket);

  /**
   * @brief Handle a packet received by the KMS from KMS
   * @param socket the receiving socket
   */
  void HandleReadKMSs(Ptr<Socket> socket);

  /**
   * @brief Handle an incoming connection
   * @param s the incoming connection socket
   * @param from the address the connection is from
   */
  void HandleAccept(Ptr<Socket> s, const Address& from);

  /**
   * @brief Handle an connection close
   * @param socket the connected socket
   */
  void HandlePeerClose(Ptr<Socket> socket);

  /**
   * @brief Handle an connection error
   * @param socket the connected socket
   */
  void HandlePeerError(Ptr<Socket> socket);

  /**
   * @brief Handle an incoming connection
   * @param s the incoming connection socket
   * @param from the address the connection is from
   */
  void HandleAcceptKMSs(Ptr<Socket> s, const Address& from);

  /**
   * @brief Handle an connection close
   * @param socket the connected socket
   */
  void HandlePeerCloseKMSs(Ptr<Socket> socket);

  /**
   * @brief Handle an connection error
   * @param socket the connected socket
   */
  void HandlePeerErrorKMSs(Ptr<Socket> socket);
  /**
   * @brief Assemble byte stream to extract HTTPMessage
   * @param p received packet
   * @param from from address
   *
   * The method assembles a received byte stream and extracts HTTPMessage
   * instances from the stream to export in a trace source.
   */
  void PacketReceived(const Ptr<Packet> &p, const Address &from, Ptr<Socket> socket);

  /**
   * @brief Assemble byte stream to extract HTTPMessage
   * @param p received packet
   * @param from from address
   *
   * The method assembles a received byte stream and extracts HTTPMessage
   * instances from the stream to export in a trace source.
   */
  void PacketReceivedKMSs(const Ptr<Packet> &p, const Address &from, Ptr<Socket> socket);

  /**
   * @brief QKD key manager system application process the request
   * from QKDApp, and complete certain actions
   * to respond on received request.
   * @param header received HTTP header
   * @param packet received packet
   * @param socket the receiving socket
   *
   * Data structure of key managment respond
   * is described in ETSI014 document.
   */
  void ProcessRequest(HTTPMessage header, Ptr<Packet> packet, Ptr<Socket> socket);

  /**
   * @brief QKD key manager system application process the request
   * peer KMS, and complete certain actions
   * to respond on received request.
   * @param header received HTTP header
   * @param packet received packet
   * @param socket the receiving socket
   *
   * Data structure of key managment respond
   * is described in ETSI004 document.
   */
  void ProcessPacketKMSs(HTTPMessage header, Ptr<Packet> packet, Ptr<Socket> socket);

  void ProcessRequestKMS(HTTPMessage header, Ptr<Socket> socket);

  void ProcessResponseKMS(HTTPMessage header, Ptr<Packet> packet, Ptr<Socket> socket);

  void ProcessPPRequest(HTTPMessage header, Ptr<Packet> packet, Ptr<Socket> socket);

  /**
   * @brief Start key relay function
   * @param dstKmNodeId destination KM node
   * @param amount amount of key material
   */
  //void Relay(uint32_t dstKmNodeId, uint32_t amount);
  void Relay(uint32_t dstKmNodeId, uint32_t amount, uint32_t relayUrgencyBits = 0);

  FillResult RelayDirectEmergency(uint32_t relayDstKmNodeId,
                                uint32_t nextHop,
                                uint32_t amount,
                                uint32_t relayUrgencyBits);

  /**
   * @brief Process key relay request
   * @param header http request
   * @param socket receiving socket
   */
  void ProcessRelayRequest(HTTPMessage headerIn, Ptr<Socket> socket);

  /**
   * @brief Process key relay response
   * @param headerIn http response
   */
  void ProcessRelayResponse(HTTPMessage headerIn);

  /*
   * @brief Process OPEN_CONNECT request - ETSI QKD GS 004
   * @param header received request
   * @param socket receiving socket
   */
  void ProcessOpenConnectRequest(HTTPMessage header, Ptr<Socket> socket);

  /*
   * @brief Process GET_KEY request - ETSI QKD GS 004
   * @param ksid Unique identifier of the association
   * @param header received request
   * @param socket receiving socket
   */
  void ProcessGetKey004Request(std::string ksid, HTTPMessage header, Ptr<Socket> socket);

  /*
   * @brief Process CLOSE request - ETSI QKD GS 004
   * @param ksid Unique identifier of the association
   * @param header received request
   * @param socket receiving socket
   */
  void ProcessCloseRequest(std::string ksid, HTTPMessage header, Ptr<Socket> socket);

  /*
   * @brief Process NEW_APP request
   * @param header received request
   * @param socket receiving socket
   */
  void ProcessNewAppRequest(HTTPMessage header, Ptr<Socket> socket);

  void ProcessNewAppResponse(HTTPMessage header, Ptr<Socket> socket);

  void RegisterRequest(std::string ksid);

  void ProcessRegisterRequest(HTTPMessage header, std::string ksid, Ptr<Socket> socket);

  void ProcessRegisterResponse(HTTPMessage header, Ptr<Socket> socket);

  void PrepareSinkSocket();

  void ProcessFillRequest(HTTPMessage headerIn, std::string resource, Ptr<Socket> socket);

  void ProcessFillResponse(HTTPMessage headerIn, Ipv4Address from);

  /**
   * @brief process transform request
   * @param header receiving http header
   * @param socket receiving socket
   */
  void ProcessSKeyCreateRequest(HTTPMessage header, Ptr<Socket> socket);

  /**
   * @brief process transform response
   * @param header receiving http header
   * @param socket receiving socket
   */
  void ProcessSKeyCreateResponse(HTTPMessage header, Ptr<Socket> socket);

  /**
   * @brief process close request from peer KMS
   * @param header receiving http header
   * @param socket receiving socket
   * @param ksid unique key stream identifier
   *
   * When QKDApp initiate etsi004 close request, its local KMS should release quantum keys
   * currently assign to the key stream association. To do so, KMS should sync with peer KMS.
   * This function perform necessery processing on the peer KMS to do sync.
   */
  void ProcessKMSCloseRequest(HTTPMessage header, Ptr<Socket> socket, std::string ksid);

  /**
   * @brief process close response from peer KMS
   * @param header receiving http header
   * @param socket receiving socket
   */
  void ProcessKMSCloseResponse(HTTPMessage header, Ptr<Socket> socket);

  /**
   * @brief release key stream association
   * @param ksid unique key stream identifier
   * @param surplusKeyId unique key identifier for surplus key material in dedicated association buffer
   * @param syncIndex unique key index in dedicated association buffer for synchronisation
   */
  void ReleaseAssociation(std::string ksid, std::string surplusKeyId, uint32_t syncIndex);

  /**
   * @brief Validate request and probe ability to fullfil valid request
   * @param number number of requested keys
   * @param size requested keys size
   * @param buffer associated buffer
   * @return json error structure
   *
   * Funtion returns an empty json if the request is valid and can be fullfiled.
   */
  nlohmann::json Check014GetKeyRequest(uint32_t number, uint32_t size, Ptr<SBuffer> buffer);

  /**
   * @brief Create key container data structure described in ETSI014 document.
   * @param keys vector of pointers on the QKD key
   * @return json data structure for key container
   */
  nlohmann::json CreateKeyContainer(std::vector<Ptr<QKDKey>> keys);

private:

  struct QoS
  {
    uint32_t chunkSize; //Key_chunk_size
    uint32_t maxRate; //Max_bps
    uint32_t minRate; //Min_bps
    uint32_t jitter; //Jitter
    uint32_t priority; //Priority
    uint32_t timeout; //Timeout
    uint32_t TTL; //Time to Live
    //metadata mimetype is left out
  };

  struct ChunkKey
  {
    uint32_t index;
    uint32_t chunkSize;
    bool ready;
    std::string key; //key of key_chunk_size
    //std::vector<std::pair<std::string, std::pair<uint32_t, uint32_t> > > keyIds; //"QKDKey"s that form ChunkKey
                        //keyId                  start      end
  };

  struct HttpQuery
  {
    RequestType method_type; //For every query!

    //RELAY_KEYS
    std::string req_id;
    uint32_t prev_hop_id;
    Ipv4Address prev_hop_address;
    std::string request_uri;
    uint32_t next_hop_id;

    //Specific to new FILL method
    uint32_t peerNodeId;
    std::vector<std::string> keyIds;
    std::string sBuffer;

    //Specific to TRANSFORM / SKEY_CREATE(new)
    //uint32_t transform_key_size;
    //uint32_t transform_key_number;
    //std::vector<std::string> transform_key_IDs;
    //std::vector<std::string> to_transform_key_IDs;
    std::string surplus_key_ID;
    std::string sae_id; //Needed to specify buffer to fetch the key from

    //Specific to ETSI 004(NEW_APP)
    std::string source_sae;
    std::string destination_sae;
    std::string ksid;

    //Specific to ETSI 004(KMS CLOSE)
    uint32_t sync_index;

    //
    uint32_t relay_flow_id = 0;
    uint32_t requested_bits = 0;

  };

  struct Association004 //Holds information of the association and dedicated key store
  {
    std::string srcSaeId; //Source application that requested the KSID
    std::string dstSaeId; //Destination application
    uint32_t srcNodeId; //Source KM node ID
    uint32_t dstNodeId; //Destination KM node ID
    Ipv4Address dstKmsAddr; //Address of the destination KMS. Important!
    QoS qos; //Quality of service
    bool peerRegistered; //KMS must know the state of connection for association on peer KMS!
    Ptr<SBuffer> stre_buffer; //A pointer on a SBUFFER
  };
  
  /**
   * @brief Help function to create relay SBuffers
   * @param srcNodeId source KM node ID
   * @param dstNodeId peer  KM node ID
   * @param descrition buffer description used for QKDGraph
   *
   * It is called to create new SBuffers for relay on demand.
   */
  Ptr<SBuffer> CreateRelaySBuffer(uint32_t srcNodeId, uint32_t dstNodeId, std::string description);

  std::map<std::string, Association004> m_associations004; //Associations map

  Ptr<Socket> m_sinkSocket;       // Associated socket

  Ipv4Address m_local;        //!< Local address to bind to

  uint32_t m_port;        //!< Local port to bind to

  uint32_t m_totalRx;      //!< Total bytes received

  uint32_t m_totalRxKMSs;      //!< Total bytes received between KMSs

  TypeId m_tid;

  std::string m_km_id; //Unique identifier assigned to Key Manager

  Ptr<QCenController> m_cen_controller; //!< Asigned Q centralized controler for routing!

  Ptr<QKDControl> m_controller; //!< Asigned QKDN controller

  std::map<uint32_t, uint32_t> m_link_states; //!<Notified link states!

  std::map<uint32_t, Ptr<QBuffer> > m_qbuffers; //!< Q-buffers for every QKD connection

  std::map<uint32_t, Ptr<SBuffer> > m_keys_enc; //!< LOCAL S-buffers for the outbound point-to-point usage

  std::map<uint32_t, Ptr<SBuffer> > m_keys_dec; //!< LOCAL S-buffers for the inbound point-to-poit usage

  std::map<std::string, uint32_t> m_qkdmodules;    //!< QKD modules and KM node ID they connect to

  uint32_t m_kms_id;

  uint32_t m_kms_key_id; //key counter to generate unique keyIDs on KMS

  EventId m_closeSocketEvent;

  std::map<std::string, EventId > m_scheduledChecks;

  /// Traced Callback: received packets, source address.
  TracedCallback<Ptr<const Packet>, const Address &> m_rxTrace;
  TracedCallback<Ptr<const Packet> > m_txTrace;
  TracedCallback<Ptr<const Packet>, const Address &> m_rxTraceKMSs;
  TracedCallback<Ptr<const Packet> > m_txTraceKMSs;

  TracedCallback<const std::string&, const std::string&, const uint32_t&> m_qkdKeyGeneratedTrace;   //Generated key material!
  TracedCallback<const std::string&, const std::string&, const uint32_t&> m_keyServedTrace; //Total amount of key material served by KMS
  TracedCallback<const uint32_t&, const uint32_t&, const uint32_t&> m_keyConsumedLink; //Total amount of key material consumed for direct p2p usage!
  TracedCallback<const uint32_t&, const uint32_t&, const uint32_t&, const uint32_t&> m_keyConsumedRelay;       //Amount of relayed key material
  TracedCallback<const uint32_t&, const uint32_t&, const uint32_t&> m_keyWasteRelay;          //Amount of wasted key material(traced on source node, and failed relay node only)

  uint32_t m_maxKeyPerRequest; //Maximal number of keys per request QKDApp can ask for
  uint32_t m_minKeySize; //Minimal size of key QKDApp can request from KMS
  uint32_t m_maxKeySize; //Maximal size of key QKDApp can request from KMS 


  uint32_t m_maxSBufferSizeInBits; //Maximal size of LOCAL SBuffer in bits
  uint32_t m_minSBufferSizeInBits; //Minimal size of LOCAL SBuffer in bits
  uint32_t m_thrSBufferSizeInBits; //Threshold value of LOCAL SBuffer in bits

  std::unordered_map<Address, Ptr<Packet>, AddressHash> m_buffer; //!< Buffer for received packets(TCP segmentation)
  std::unordered_map<Address, Ptr<Packet>, AddressHash> m_bufferKMS; //!< Buffer for received packets(TCP segmentation)

  std::map<Ipv4Address, std::pair<Ptr<Socket>, Ptr<Socket> > > m_socketPairsKMS;  //!< we do not know which KMS is going to initialize new TCP connection to peer KMS. Therefore, we have two sockets(sink and send) per node.

  Ptr<Node> m_node; //<! node on which KMS is installed
  std::map<Ptr<Socket>, Ptr<Packet> > m_packetQueues; //!< Buffering unsend messages due to connection problems

  Ptr<QKDKMSQueueLogic> m_queueLogic; //!< KMS Queue Logic for ETSI 004 QoS handling

  std::vector<Ptr<QBuffer> > m_qbuffersVector; //!< The list of QBuffers is necessary for plotting

  /**
    @toDo:following functions
    */
  void ConnectionSucceeded(Ptr<Socket> socket);
  void ConnectionFailed(Ptr<Socket> socket);
  void DataSend(Ptr<Socket>, uint32_t); // for socket's SetSendCallback

  void ConnectionSucceededKMSs(Ptr<Socket> socket);
  void ConnectionFailedKMSs(Ptr<Socket> socket);
  void DataSendKMSs(Ptr<Socket>, uint32_t); // for socket's SetSendCallback


  /**
   *     HTTP handling
   *
   * Each application can open only one connection with its local KMS(current socket).
   * Each KMS can have only one connection with arbitrary KMS(current socket).
   */

  std::map<Ipv4Address, std::vector<HttpQuery> > m_httpRequestsQueryKMS;
  //std::map<Ipv4Address, std::unordered_map<std::string, HttpQuery> > m_httpProxyRequests;
  std::unordered_map<std::string, HttpQuery> m_httpProxyRequests;
  std::multimap<std::string, Ptr<Socket> > m_http004App; //SAE_ID, receiving socket

  /**
   * @brief remember HTTP request made to peer KMS
   * @param dstKms destination kms IP address
   * @param request request parameters
   */
  void HttpKMSAddQuery(Ipv4Address dstKms, HttpQuery request);

  /**
   * @brief remove mapped HTTP response from query
   * @param dstKms destination kms IP address
   */
  void HttpKMSCompleteQuery(Ipv4Address dstKms);

  /**
   * @brief obtain method_type to map the HTTP response
   * @param dstKms destination KMS IP address
   * @return RequestType method function
   */
  RequestType HttpQueryMethod(Ipv4Address dstKms);

  void Http004AppQuery(std::string saeId, Ptr<Socket> socket);

  void Http004AppQueryComplete(std::string saeId);

  Ptr<Socket> GetSocketFromHttp004AppQuery(std::string saeId);


  /**
   * @brief Save query
   * @param query http query
   */
  void HttpProxyRequestAdd(HttpQuery query);

  /**
   * @brief Get saved query
   * @param reqId request identifier
   * @return HttpQuery query
   */
  HttpQuery GetProxyQuery(std::string reqId);

  /**
   * @brief Remove proxy query when processed
   * @param reqId request identifier
   */
  void RemoveProxyQuery(std::string reqId);


  Ipv4Address GetDestinationKmsAddress(Ptr<Socket> socket);

  /**
   * @brief Prepare send socket to communicate with peer KMS Application
   * @param uint32_t destination SAE ID
   */
  void CheckSocketsKMS(Ipv4Address dstSaeId);

  /**
   * @brief Obtain send socket
   * @param kmsDstAddress Address of the destination KMS
   * @return Socket send socket
   */
  Ptr<Socket> GetSendSocketKMS(Ipv4Address kmsDstAddress);

  /**
   * @brief Convert packet to string
   * @param packet the packet
   * @return string packet
   */
  std::string PacketToString(Ptr<Packet> packet);

  /**
   * @brief Read the parameters from the JSON OPEN_CONNECT structure!
   * @param &dstSaeId destination secure application entity
   * @param &srcSaeId source secure application entity
   * @param &inQos requested QoS
   * @param &ksid Unique identifier of the association
   * @param jOpenConncetRequest JSON structure of the OPEN_CONNECT call
   */
  void ReadJsonQos(
      QKDKeyManagerSystemApplication::QoS &inQos,
      nlohmann::json jOpenConnectRequest );

  /**
   * @brief Read parameters from URI
   * @param s string URI
   * @return vector of uri parameters
   */
  std::vector<std::string> ReadUri(std::string s);

  /**
   * @brief Create a new assocation
   * @param srcSaeId source secure application entity
   * @param dstSaeId destination secure application entity
   * @param inQos Quality of Service
   * @param ksid Unique identifier of the association
   * @return string Unique identifier of the association
   *
   * Input ksid can be empty if it is not predefined. In that case
   * new ksid is generated for this new association and return from
   * the function.
   */
  std::string CreateKeyStreamSession(
      std::string srcSaeId, std::string dstSaeId,
      QKDKeyManagerSystemApplication::QoS inQos,
      std::string ksid );

  /**
   * @brief Make NEW_APP request to peer KMS
   * @param ksid Unique identifier of the association
   */
  void NewAppRequest(std::string ksid);

  /**
   * @brief Check the state of a single assocation
   * @param ksid Unique identifier of the association
   */
  void CheckEtsi004Association(std::string ksid);

  /**
   * @brief schedule next event in an attempt to fill association buffer
   * @param t time shift
   * @param action name of the action
   * @param ksid unique identifier of the association
   * @return uint32_t schedule event ID
   */
  void ScheduleCheckEtsi004Association(Time t, std::string action, std::string ksid);

  void ScheduleReleaseAssociation(Time t, std::string action, std::string ksid, std::string surplusKeyId, uint32_t syncIndex);

  /**
   * @brief Add key to dedicated key store corresponding to association identified with KSID
   * @param ksid Unique identifier of the association
   * @param key The QKD key being added to the store
   */
  void AddKeyToAssociationDedicatedStore(std::string ksid, Ptr<QKDKey> key);

  /**
   * @brief Generate UUID
   * @return string UUID
   */
  std::string GenerateUUID();

  /**
   * @brief Generate random string with given length
   * @param len string length
   * @return string random string
   */
  std::string GenerateRandomString(const int len, const uint32_t seed = 0);

  /**
   * @brief Start s-buffers control -- monitoring
   * @param dstKmNodeId remote KM node ID
   */
  void StartSBufferClients(uint32_t dstKmNodeId);

  /**
   * @brief Fill s-buffer
   * @param dstKmNodeId remote KM node ID
   * @param direction s-buffer type
   * @param amount key amount
   */
  //17.3.
  //void Fill(uint32_t dstKmNodeId, std::string direction,  uint32_t amount);
    ///////////////////////////////////////
    /**
   * @brief Why are we filling a LOCAL_SBUFFER?
   * LOCAL_FILL = ordinary LOCAL_SBUFFER charging from QBuffer
   * RELAY_FEED = proactive feeder charging because RELAY_SBUFFER needs material
   */
  /*enum class FillReason
  {
    LOCAL_FILL = 0,
    RELAY_FEED = 1
  };*/

  enum class FillReason
  {
    LOCAL_FILL       = 0,
    RELAY_FEED       = 1,
    PREPOSITION_FEED = 2
  };

  enum class RelayBorrowPolicy
  {
    EQ   = 0,  // equal-share
    RATE = 1,  // weighted by offered rate
    PRIO = 2,  // weighted by priority
    HYB  = 3   // hybrid: rate + priority
  };

  /**
   * @brief Fill s-buffer
   * @param dstKmNodeId remote KM node ID
   * @param direction s-buffer type
   * @param amount key amount
   * @param reason why the fill is triggered
   */
  FillResult Fill(uint32_t dstKmNodeId,
            std::string direction,
            uint32_t amount,
            FillReason reason = FillReason::LOCAL_FILL);
    ///////////////////////////////////////////
  
  /**
   * @brief check s-buffer levels
   * @param dstKmNodeId remote KM node ID
   */
  void SBufferClientCheck(uint32_t dstKmNodeId);

  Ptr<SBuffer> GetSBuffer(uint32_t dstKmNodeId, std::string type);

  uint32_t GetRelayDeficitBits(uint32_t relayDstKmNodeId) const;
  uint32_t GetRelaySelectionScoreBits(uint32_t relayDstKmNodeId);
  uint32_t SelectRelayWinnerForNextHop(uint32_t nextHop);

  bool SharesFeederWithFixedWinner(uint32_t relayDstKmNodeId, uint32_t nextHop) const;
  uint32_t GetFixedWinnerFeederReserveBits(uint32_t keySizeBits) const;

  bool IsFixedWinnerFeeder(uint32_t localDstKmNodeId) const;
  
  uint32_t GetProtectedRelayWinnerForNextHop(uint32_t nextHop);
  uint32_t GetRelayArbitrationWinnerForNextHop(uint32_t nextHop);
  uint32_t GetSourcePreferredRelayWinnerForNextHop(uint32_t nextHop) const;

  bool HasRelayContenderOnNextHop(uint32_t nextHop) const;
  bool HasMultipleRelayContendersOnNextHop(uint32_t nextHop) const;
  bool UpdateRelayContentionEpoch(uint32_t nextHop);

  uint32_t GetRelayActiveThresholdBits(uint32_t nextHop) const;

  double GetRelayPolicyWeight(uint32_t relayDstKmNodeId, uint32_t nextHop) const;
  double GetRelayPolicyWeightSumForNextHop(uint32_t nextHop) const;
  uint32_t GetRelayBorrowBudgetBits(uint32_t nextHop, uint32_t keySizeBits) const;
  uint32_t GetRelayAllocatedBorrowBits(uint32_t relayDstKmNodeId,
                                      uint32_t nextHop,
                                      uint32_t keySizeBits,
                                      uint32_t requestedBits);

  uint32_t GetDominantRelayForNextHop(uint32_t nextHop) const;
  bool PassRelayBorrowCooldown(uint32_t relayDstKmNodeId) const;
  uint32_t ApplyDominantFlowGuard(uint32_t relayDstKmNodeId,
                                  uint32_t nextHop,
                                  uint32_t keySizeBits,
                                  uint32_t candidateBits) const;

  Ipv4Address GetPeerKmAddress(uint32_t dstKmNodeId);

    //17.3
  /*std::map<uint32_t, Ipv4Address> m_peerAddressTable; //!<IP address of peer KM nodes

  Ptr<QKDEncryptor> m_encryptor;*/

  //17.3.
  std::map<uint32_t, Ipv4Address> m_peerAddressTable; //!<IP address of peer KM nodes

  // If true, RELAY_SBUFFER deficit may proactively refill feeder LOCAL_SBUFFER(nextHop, enc)
  bool m_enableRelayAwareFill = false;

  // A5.1: among RELAY_SBUFFERs sharing one feeder nextHop, choose one candidate
  bool m_enableMultiDownstreamSelection = false;

  // A10: choose one random relay branch when guarded borrow is needed
  bool m_enableRelayRandomSelection = false;

  // A10: guarded relay borrowing is allowed only after feeder QBuffer hits threshold
  bool m_enableRelayBorrowOnlyBelowThreshold = false;

  // RNG used only for A10 random winner choice
  Ptr<UniformRandomVariable> m_relayWinnerUniformRv;

  // A11: after a successful guarded borrow, keep a short local lease on the feeder
  // so that the newly borrowed relay-help is effectively used by the selected flow.
  bool   m_enableRelayWinnerLease = false;
  double m_relayWinnerLeaseSec    = 5.00;

    // Overlay mode:
  // keep baseline service behavior intact and only periodically select
  // one relay winner that may use protected below-threshold borrowing.
  bool   m_enablePeriodicRelayWinnerOverlay = false;
  double m_periodicRelayWinnerPeriodSec     = 10.00;

    // ------------------------------------------------------------
  // Source-driven relay winner recommendation (hierarchical V1)
  // ------------------------------------------------------------
  bool     m_enableSourceWinnerRecommendation = false;
  bool     m_enableSourceWinnerCoordinator = false;
  bool     m_sourceWinnerStrictMode = true;
  bool     m_enableSourceWinnerDebugLog = false;

  double   m_sourceWinnerPeriodSec   = 10.0;
  double   m_sourceWinnerValiditySec = 12.0;

    uint64_t m_sourceWinnerEpochCounter = 0;
  EventId  m_sourceWinnerEvent;

  // ------------------------------------------------------------
    // A20 NeedScore winner selection + cached path feedback
  // ------------------------------------------------------------
  bool   m_enableSourceNeedScore = true;
  bool   m_enableSourcePathFeedbackFactor = true;

  // Optional A20-PROBE extension:
  // Source KMS first preselects top-k flows by NeedScore and then asks the
  // downstream relay path for an aggregated feasibility decision before a
  // final winner recommendation is sent. Probe messages do not expose full
  // buffer state and do not consume key material.
  bool     m_enableSourcePathFeasibilityProbe = false;
  uint32_t m_sourceProbeTopK = 2;
  double   m_sourceProbeWaitSec = 0.05;
  double   m_sourceProbeRequiredFeasibilityFrac = 1.0;
  double   m_sourceProbeTtlSec = 2.0;

  uint64_t m_sourcePathProbeCounter = 0;
  uint64_t m_sourcePathProbeRoundCounter = 0;
  EventId  m_sourcePathProbeFinalizeEvent;

  struct SourcePathProbeState
  {
    bool active = false;
    bool completed = false;
    uint64_t probeId = 0;
    uint64_t roundId = 0;
    uint32_t relayDstKmNodeId = 0;
    uint32_t originKmNodeId = 0;
    uint32_t upstreamKmNodeId = 0;
    uint32_t downstreamKmNodeId = 0;
    uint32_t requestedBits = 0;
    uint32_t feasibleBits = 0;
    uint32_t checkedHopCount = 0;
    double needScore = 0.0;
    double createdSec = 0.0;
    double validUntilSec = 0.0;
    bool safe = false;
    std::string reason = "none";
  };

  std::map<uint64_t, SourcePathProbeState> m_sourcePathProbeById;

  // NeedScore(d) =
  // wD*D + wR*R + wH*H + wP*P + wS*S - wC*C
    double m_sourceNeedDeficitWeight = 0.50;
  double m_sourceNeedRateWeight = 0.10;
  double m_sourceNeedHopWeight = 0.25;
  double m_sourceNeedPriorityWeight = 0.10;
  double m_sourceNeedStarvationWeight = 0.10;
  double m_sourceNeedRecentHelpPenaltyWeight = 0.15;

  // Normalization windows for starvation and recent-help terms.
  double m_sourceNeedStarvationWindowSec = 30.0;
  double m_sourceNeedRecentHelpWindowSec = 30.0;

  // If no valid path feedback exists, use 1.0.
  // If a path recently failed or committed only partially, never fully
  // eliminate the destination; keep a small exploration floor.
  double m_sourcePathFeedbackFloor = 0.25;
  double m_sourcePathFeedbackTtlSec = 60.0;

  struct SourcePathFeedbackState
  {
    bool initialized = false;
    double lastUpdateSec = 0.0;

    bool lastSuccess = false;
    uint64_t lastTxId = 0;

    uint32_t lastCommittedBits = 0;
    uint32_t lastCapBits = 0;

    double pathFeasibility = 1.0;

    uint64_t successCount = 0;
    uint64_t failCount = 0;

    std::string lastReason = "none";
  };

  std::map<uint32_t, SourcePathFeedbackState> m_sourcePathFeedbackByDst;

  SourceRelayWinnerHint m_activeSourceWinnerHint;

  // Clean A18 ticket mode:
  // once per period, one feeder-local relay destination gets a single
  // below-threshold borrow ticket. After the first successful borrow request,
  // the ticket is consumed. Threshold drop is still committed in ProcessFillResponse().
  bool   m_enablePeriodicRelayBorrowTicket   = false;
  double m_periodicRelayBorrowTicketPeriodSec = 10.00;

  struct RelayBorrowTicketState
  {
    uint32_t relayDstKmNodeId = 0;
    double validUntilSec = 0.0;
    double nextIssueSec = 0.0;
    bool consumed = false;
  };

  std::map<uint32_t, RelayBorrowTicketState> m_relayBorrowTicketByNextHop;

  // active winner lease per feeder nextHop
  std::map<uint32_t, uint32_t> m_activeBorrowWinnerByNextHop;
  std::map<uint32_t, double>   m_activeBorrowWinnerUntilSecByNextHop;
  // next scheduled overlay winner refresh per feeder nextHop
  std::map<uint32_t, double>   m_periodicRelayWinnerNextElectionSecByNextHop;

  // A17.1:
  // sticky bootstrap winner used only for relay-side feeder arbitration
  // before the first committed lease / pending borrow / pending assist exists.
  std::map<uint32_t, uint32_t> m_bootstrapRelayWinnerByNextHop;

  // A18:
  // feeder-local contention epoch gating.
  // Winner selection is active only while the feeder is in contention epoch.
  bool     m_enableRelayContentionEpoch = false;
  uint32_t m_relayContentionEnterBandBits = 10240;
  uint32_t m_relayContentionExitBandBits  = 20480;

  std::map<uint32_t, bool> m_relayContentionActiveByNextHop;

  // A5.2: fairness / starvation extension on top of largest-deficit-first
  bool     m_enableRelayFairness = false;
  uint32_t m_relayStarvationBonusBitsPerSec = 1024;
  uint32_t m_relayStarvationBonusCapBits    = 16384;

    // A18 / P1 scoring:
  // explicit administrator-defined priority bonus
  bool     m_enableRelayPriorityBias = true;
  double   m_relayPriorityBiasFrac   = 0.25;
  uint32_t m_relayPriorityBonusCapBits = 16384;

  // explicit distance-aware bias using actual path length (hop count)
  bool     m_enableRelayDistanceBias = true;
  double   m_relayDistanceBiasFrac   = 0.35;
  uint32_t m_relayDistanceBonusCapBits = 16384;

  // debug score decomposition log
  bool     m_enableRelayScoreDebugLog = true;

    // new: hybrid base score = normalized deficit + normalized offered-rate pressure
  bool     m_enableRelayRateAwareBaseScore = true;
  double   m_relayBaseDeficitWeightFrac    = 0.65;
  double   m_relayBaseRateWeightFrac       = 0.35;

  double   m_relayRecentHelpPenaltyFrac = 0.0; // 0 => vypnuto

    // --- local starvation debt ---
  bool     m_enableRelayFlowDebt = false;
  double   m_relayFlowDebtGainFrac = 0.25;      // kolik z aktuálního deficitu přičtu do debt
  double   m_relayFlowDebtWeightFrac = 0.50;    // jak silně debt vstupuje do score
  uint32_t m_relayFlowDebtCapBits = 131072;     // saturace debt

  // --- lightweight remote urgency exchange ---
  bool     m_enableRelayUrgencyExchange = false;
  double   m_remoteRelayUrgencyWeightFrac = 0.50;
  uint32_t m_remoteRelayUrgencyCapBits = 131072;
  double   m_remoteRelayUrgencyTtlSec = 2.0;    // jak dlouho je remote urgency platná

  // last simulation time when a relay destination actually received help
  //std::map<uint32_t, double> m_lastRelayAssistSec;

   
  // A5.2 QoS borrow policy
  uint32_t m_relayBorrowPolicyRaw = 0;   // 0=EQ,1=RATE,2=PRIO,3=HYB

  // kolik z relay borrow window smíme použít v jednom guardovaném zásahu
  double   m_relayBorrowBudgetFrac = 0.50;

  // absolutní cap pro jeden guarded relay-feed zásah; 0 => 1 key
  uint32_t m_relayBorrowBatchCapBits = 0;

  // váhy pro HYB
  double   m_relayHybridRateWeight     = 0.50;
  double   m_relayHybridPriorityWeight = 0.50;

  // NEW: priority only as tie-breaker
  bool     m_relayPriorityTieBreakerOnly = false;
  double   m_relayPriorityTieBreakWeight = 0.05;

  // NEW: protect dominant downstream branch sharing the same feeder
  bool     m_enableDominantFlowGuard = false;
  double   m_relayDominantGuardFrac  = 0.70;  // reserve this fraction for dominant branch

  // NEW: cooldown between successful borrow assists to the same relay dst
  double   m_relayBorrowCooldownSec = 0.25;

  // per-relay-flow QoS metadata
  std::map<uint32_t, uint32_t> m_relayOfferedRateBps;
  std::map<uint32_t, uint32_t> m_relayPriority;

  // last simulation time when a relay destination actually received help
  std::map<uint32_t, double> m_lastRelayAssistSec;

  // NEW: last simulation time when a relay destination actually consumed guarded borrow
  std::map<uint32_t, double> m_lastRelayBorrowSec;

  //////////////////////////


    // ---------------- SBuffer bottleneck diagnostics ----------------
  struct SBufferDiagStats
  {
    bool initialized = false;

    double lastSampleSec = 0.0;
    uint32_t lastState = 0;

    uint64_t samples = 0;

    uint32_t minReadyBits = 0;
    uint32_t minTotalBits = 0;

    double timeReadySec = 0.0;
    double timeWarningSec = 0.0;
    double timeChargingSec = 0.0;
    double timeEmptySec = 0.0;
    double timeOtherSec = 0.0;

    uint64_t failCount = 0;
    uint64_t failBits = 0;

    uint64_t servedCount = 0;
    uint64_t servedBits = 0;
  };

  std::map<std::string, SBufferDiagStats> m_sbufDiagStats;

  std::string GetSBufferTypeName(Ptr<SBuffer> sb);
  std::string GetSBufferDiagKey(uint32_t dstKmNodeId,
                                const std::string& direction,
                                Ptr<SBuffer> sb);

  void LogSBufferDiag(const std::string& tag,
                      const std::string& reason,
                      uint32_t dstKmNodeId,
                      const std::string& direction,
                      Ptr<SBuffer> sb,
                      const std::string& appId,
                      uint32_t requiredBits);

  void NoteSBufferDiagFail(const std::string& reason,
                           uint32_t dstKmNodeId,
                           const std::string& direction,
                           Ptr<SBuffer> sb,
                           const std::string& appId,
                           uint32_t requiredBits);

  void NoteSBufferDiagServed(const std::string& reason,
                             uint32_t dstKmNodeId,
                             const std::string& direction,
                             Ptr<SBuffer> sb,
                             const std::string& appId,
                             uint32_t servedBits);

  void PrintSBufferDiagSummary();

  // ---------------- P2 baseline instrumentation ----------------
  // Multiple applications may share the same relay destination (same dstKmNodeId),
  // i.e., the same relay SBuffer. First P2 step: observe and log this contention
  // without changing service behaviour.

  void NoteP2AppSeen(uint32_t relayDstKmNodeId, const std::string& appId);
  void NoteP2AppServed(uint32_t relayDstKmNodeId, const std::string& appId, uint32_t servedBits);
  uint32_t GetP2ObservedAppCount(uint32_t relayDstKmNodeId) const;

  double ComputeP2AppScore(uint32_t relayDstKmNodeId,
                           const std::string& appId,
                           double nowSec) const;

  bool ShouldDelayP2App(uint32_t relayDstKmNodeId,
                        const std::string& appId,
                        double nowSec) const;

  std::map<uint32_t, std::set<std::string>> m_p2ObservedAppsByRelayDst;
  std::map<uint32_t, std::map<std::string, uint64_t>> m_p2ServedBitsByRelayDstApp;
  std::map<uint32_t, std::map<std::string, uint64_t>> m_p2ServedRequestsByRelayDstApp;
  std::map<uint32_t, std::map<std::string, double>>   m_p2LastServeSecByRelayDstApp;

  std::map<uint32_t, std::map<std::string, uint32_t>> m_p2ConfiguredRateByRelayDstApp;
  std::map<uint32_t, std::map<std::string, uint32_t>> m_p2PriorityByRelayDstApp;

  // P2 controls:
  // keep stock A0 clean by default; enable only in dedicated P2 scenario.
  bool   m_enableP2SharedDstInstrumentation = false;
  bool   m_enableP2SoftArbitration = false;
  double m_p2AgeWeight = 0.35;
  double m_p2ServedBitsPenaltyWeight = 0.60;
  double m_p2ServedRequestsPenaltyWeight = 0.80;
  double m_p2SwitchMargin = 0.10;
  double m_p2PriorityWeight = 0.0;

  Ptr<QKDEncryptor> m_encryptor;
  ////////////////

};

} // namespace ns3

#endif /* QKD_APPLICATION_H */

