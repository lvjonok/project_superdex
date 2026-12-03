#pragma once

#include "CoreMinimal.h"
#include "MetaTeleopProtocol.h"
#include "SuperDexPoseSource.h"
#include "SuperDexPoseTypes.h"
#include "Tickable.h"

#include "SuperDexMetaTeleopPoseSource.generated.h"

class FSocket;
class FUdpSocketReceiver;
struct FActorsInitializedParams;

/**
 * Pose source for the meta-teleop Quest app's hand stream (finger_joints, UDP multicast), so hand
 * teleop needs no OpenXR runtime on this machine. Produces poses on the OpenXR skeleton bot with
 * the OpenXR pose source's helpers; the frame conversion is in MetaTeleopProtocol.h.
 *
 * A receiver thread keeps the latest packet; Tick turns it into poses on the game thread.
 *
 * Selection: at world start the source adds itself to every SuperDexPlayerStart's pose source
 * lists, first (the default) when no XR headset is active, last otherwise (Ctrl+S / Alt+S cycle).
 */
UCLASS()
class SUPERDEXMETATELEOPPOSESOURCE_API USuperDexMetaTeleopPoseSource
    : public USuperDexPoseSource,
      public FTickableGameObject {
  GENERATED_BODY()

 public:
  virtual bool ShouldCreatePoseSource(UWorld* World) const override;

  virtual bool GetPose(const ESuperDexHandedness Handedness, FSuperDexPose& OutPose) override;

  /** The OpenXR skeleton bot of the hand (GetSkeletonBot_OpenXR). */
  virtual UMochiArticulationBase* GetBot(const ESuperDexHandedness Handedness) const override;

  /**
   * Builds the pose of a hand from a decoded packet as the OpenXR pose source does: joint
   * rotations, hand scale and (per the OpenXR source's setting) pinch correction.
   */
  static bool MakePose(
      const MetaTeleop::FHand& Hand,
      const ESuperDexHandedness Handedness,
      FSuperDexPose& OutPose);

  /** FTickableGameObject interface */
  virtual UWorld* GetTickableGameObjectWorld() const override;
  virtual ETickableTickType GetTickableTickType() const override;
  virtual bool IsTickable() const override;
  virtual bool IsTickableInEditor() const override;
  virtual void Tick(float DeltaTime) override;
  virtual TStatId GetStatId() const override;

 protected:
  virtual void Initialize() override;
  virtual void BeginDestroy() override;

 private:
  void OnActorsInitialized(const FActorsInitializedParams& Params);
  void Receive(TConstArrayView<uint8> Packet, const FString& Sender);
  void SendSetRate();
  void LogStats(const MetaTeleop::FHand (&Hands)[2], double ElapsedSeconds);

  FSocket* Socket = nullptr;
  FSocket* ControlSocket = nullptr;
  FUdpSocketReceiver* Receiver = nullptr;

  FCriticalSection PacketLock;
  MetaTeleop::FHand LatestHands[2];
  double LastPacketSeconds = 0.0;
  int32 NumPackets = 0;
  int32 NumBadPackets = 0;
  FString LastSender;

  FCriticalSection StateLock;
  FSuperDexPose PoseCache[2];

  double NextControlSeconds = 0.0;
  double LastStatsSeconds = 0.0;
  bool bWasReceiving = false;
};
