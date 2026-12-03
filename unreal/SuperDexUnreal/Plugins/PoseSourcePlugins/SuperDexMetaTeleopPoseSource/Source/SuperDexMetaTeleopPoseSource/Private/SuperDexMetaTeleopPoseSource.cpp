#include "SuperDexMetaTeleopPoseSource.h"
#include "SuperDexMetaTeleopPoseSourceSettings.h"

#include "SuperDexOpenXRPoseSource.h"
#include "SuperDexOpenXRPoseSourceSettings.h"

#include "Skeletons/SuperDexOpenXRPinch.h"
#include "Skeletons/SuperDexSkeletonBots.h"
#include "Skeletons/SuperDexSkeleton_OpenXR.h"
#include "SuperDexPlayerStart.h"
#include "SuperDexPoseFunctionLibrary.h"

#include "Common/UdpSocketBuilder.h"
#include "Common/UdpSocketReceiver.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HeadMountedDisplayTypes.h"
#include "IXRTrackingSystem.h"
#include "Interfaces/IPv4/IPv4Address.h"
#include "Interfaces/IPv4/IPv4Endpoint.h"
#include "Modules/ModuleManager.h"
#include "SocketSubsystem.h"
#include "Sockets.h"

IMPLEMENT_MODULE(FDefaultModuleImpl, SuperDexMetaTeleopPoseSource)

DEFINE_LOG_CATEGORY_STATIC(LogSuperDexMetaTeleop, Log, All);

namespace {

constexpr int32 ControlPort = 50040;
constexpr double ControlPeriodSeconds = 5.0;
constexpr double StatsPeriodSeconds = 5.0;
// A hand whose last packet is older than this is not tracked.
constexpr double StaleSeconds = 0.5;

/* The OpenXR pose source's C (GetJointToBoneRotation there): maps an OpenXR joint frame, as UE's
 * OpenXR plugin reports it, to the imported bone frame. */
const FQuat& GetJointToBoneRotation() {
  static const FQuat C = FQuat(FMatrix(
      FPlane(0.0, 1.0, 0.0, 0.0),
      FPlane(0.0, 0.0, -1.0, 0.0),
      FPlane(-1.0, 0.0, 0.0, 0.0),
      FPlane(0.0, 0.0, 0.0, 1.0)));
  return C;
}

int32 HandIndex(ESuperDexHandedness Handedness) {
  return Handedness == ESuperDexHandedness::Left ? 0 : 1;
}

/* How far the posed bot's finger tips land from the streamed ones [cm], thumb to little: small
 * when the joint frames are read right, large if the app's axis convention differs from the one
 * assumed. */
FString TipErrors(const FSuperDexPose& Pose, const MetaTeleop::FHand& Hand) {
  TArray<FString> Errors;
  for (const ESuperDexBone_OXR Tip :
       {ESuperDexBone_OXR::ThumbTip,
        ESuperDexBone_OXR::IndexTip,
        ESuperDexBone_OXR::MiddleTip,
        ESuperDexBone_OXR::RingTip,
        ESuperDexBone_OXR::LittleTip}) {
    FTransform TipToVrRoot;
    const int32 Link = USuperDexPoseFunctionLibrary::FindSuperDexPoseLinkIndex(
        Pose, SuperDexBoneNames_OXR[static_cast<int32>(Tip)]);
    Errors.Add(
        USuperDexPoseFunctionLibrary::ComputeSuperDexPoseLinkToVrRoot(Pose, Link, TipToVrRoot)
            ? FString::Printf(
                  TEXT("%.1f"),
                  FVector::Dist(
                      TipToVrRoot.GetLocation(), Hand.Locations[GetXrHandJointOfBone_OXR(Tip)]))
            : TEXT("?"));
  }
  return FString::Join(Errors, TEXT("/"));
}

} // namespace

bool USuperDexMetaTeleopPoseSource::ShouldCreatePoseSource(UWorld* World) const {
  return GetDefault<USuperDexMetaTeleopPoseSourceSettings>()->bEnabled && World != nullptr &&
      World->IsGameWorld();
}

void USuperDexMetaTeleopPoseSource::Initialize() {
  Super::Initialize();
  GetWorld()->OnActorsInitialized.AddUObject(this, &ThisClass::OnActorsInitialized);

  const USuperDexMetaTeleopPoseSourceSettings* Settings =
      GetDefault<USuperDexMetaTeleopPoseSourceSettings>();
  FIPv4Address Group;
  if (!FIPv4Address::Parse(Settings->Group, Group)) {
    UE_LOG(LogSuperDexMetaTeleop, Error, TEXT("Bad multicast group '%s'."), *Settings->Group);
    return;
  }
  Socket = FUdpSocketBuilder(TEXT("MetaTeleopHands"))
               .AsNonBlocking()
               .AsReusable()
               .BoundToPort(Settings->Port)
               .JoinedToGroup(Group)
               .WithMulticastLoopback()
               .WithReceiveBufferSize(1 << 20)
               .Build();
  if (Socket == nullptr) {
    UE_LOG(
        LogSuperDexMetaTeleop,
        Error,
        TEXT("Could not listen on %s:%d."),
        *Settings->Group,
        Settings->Port);
    return;
  }
  Receiver = new FUdpSocketReceiver(
      Socket, FTimespan::FromMilliseconds(100), TEXT("MetaTeleopHandsReceiver"));
  Receiver->OnDataReceived().BindWeakLambda(
      this, [this](const FArrayReaderPtr& Data, const FIPv4Endpoint& Sender) {
        Receive(TConstArrayView<uint8>(Data->GetData(), Data->Num()), Sender.Address.ToString());
      });
  Receiver->Start();
  UE_LOG(
      LogSuperDexMetaTeleop,
      Log,
      TEXT("Listening for meta-teleop hands on %s:%d."),
      *Settings->Group,
      Settings->Port);
}

void USuperDexMetaTeleopPoseSource::BeginDestroy() {
  delete Receiver;
  Receiver = nullptr;
  ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
  for (FSocket** S : {&Socket, &ControlSocket}) {
    if (*S != nullptr) {
      (*S)->Close();
      Sockets->DestroySocket(*S);
      *S = nullptr;
    }
  }
  Super::BeginDestroy();
}

void USuperDexMetaTeleopPoseSource::OnActorsInitialized(const FActorsInitializedParams& Params) {
  if (Params.World != GetWorld()) {
    return;
  }
  const bool bHeadsetActive = GEngine != nullptr && GEngine->XRSystem.IsValid() &&
      GEngine->XRSystem->IsHeadTrackingAllowed();
  for (TActorIterator<ASuperDexPlayerStart> It(GetWorld()); It; ++It) {
    for (TArray<TSubclassOf<USuperDexPoseSource>>* Sources :
         {&It->LeftPoseSources, &It->RightPoseSources}) {
      if (Sources->Contains(GetClass())) {
        continue;
      }
      if (bHeadsetActive) {
        Sources->Add(GetClass());
      } else {
        Sources->Insert(GetClass(), 0);
      }
    }
  }
  UE_LOG(
      LogSuperDexMetaTeleop,
      Log,
      TEXT("Added to the player start's pose sources %s."),
      bHeadsetActive ? TEXT("last (an XR headset is active)") : TEXT("first, as the default"));
}

void USuperDexMetaTeleopPoseSource::Receive(TConstArrayView<uint8> Packet, const FString& Sender) {
  MetaTeleop::FHand Hands[2];
  const bool bDecoded = MetaTeleop::DecodeFingerJoints(Packet, Hands[0], Hands[1]);
  FScopeLock Lock(&PacketLock);
  if (!bDecoded) {
    ++NumBadPackets;
    return;
  }
  LatestHands[0] = MoveTemp(Hands[0]);
  LatestHands[1] = MoveTemp(Hands[1]);
  LastPacketSeconds = FPlatformTime::Seconds();
  ++NumPackets;
  LastSender = Sender;
}

bool USuperDexMetaTeleopPoseSource::MakePose(
    const MetaTeleop::FHand& Hand,
    const ESuperDexHandedness Handedness,
    FSuperDexPose& OutPose) {
  if (!USuperDexOpenXRPoseSource::ConvertHandKeypointsToPose(
          Hand.Rotations,
          Hand.Locations[static_cast<int32>(EHandKeypoint::Wrist)],
          Handedness,
          OutPose)) {
    return false;
  }
  const double Scale = USuperDexOpenXRPoseSource::EstimateHandScale(Hand.Locations);
  OutPose.SkeletonRootToVrRoot.SetScale3D(FVector(Scale));

  // As the OpenXR source: the Quest runtime's thumb base moves with a CMC joint the bot lacks.
  if (ShouldApplyOpenXRPinchCorrection(
          GetDefault<USuperDexOpenXRPoseSourceSettings>()->bAccountForQuestHandTrackingPinch)) {
    const FQuat& RootRotation = OutPose.SkeletonRootToVrRoot.GetRotation();
    const FVector RootPosition = OutPose.SkeletonRootToVrRoot.GetTranslation();
    TArray<FTransform, TInlineAllocator<static_cast<int32>(ESuperDexBone_OXR::Count)>> BoneToWrist;
    for (int32 Bone = 0; Bone < static_cast<int32>(ESuperDexBone_OXR::Count); ++Bone) {
      const int32 Joint = GetXrHandJointOfBone_OXR(static_cast<ESuperDexBone_OXR>(Bone));
      BoneToWrist.Emplace(
          (RootRotation.Inverse() * Hand.Rotations[Joint] * GetJointToBoneRotation())
              .GetNormalized(),
          RootRotation.UnrotateVector(Hand.Locations[Joint] - RootPosition) / Scale);
    }
    USuperDexOpenXRPoseSource::CorrectPinch(Handedness, BoneToWrist, OutPose);
  }
  return true;
}

bool USuperDexMetaTeleopPoseSource::GetPose(
    const ESuperDexHandedness Handedness,
    FSuperDexPose& OutPose) {
  check(Handedness == ESuperDexHandedness::Left || Handedness == ESuperDexHandedness::Right);
  FScopeLock Lock(&StateLock);
  OutPose = PoseCache[HandIndex(Handedness)];
  return OutPose.bIsTrackingEnabled;
}

UMochiArticulationBase* USuperDexMetaTeleopPoseSource::GetBot(
    const ESuperDexHandedness Handedness) const {
  return GetSkeletonBot_OpenXR(Handedness);
}

void USuperDexMetaTeleopPoseSource::SendSetRate() {
  const USuperDexMetaTeleopPoseSourceSettings* Settings =
      GetDefault<USuperDexMetaTeleopPoseSourceSettings>();
  FIPv4Address Quest;
  if (Settings->QuestAddress.IsEmpty() || !FIPv4Address::Parse(Settings->QuestAddress, Quest)) {
    return;
  }
  if (ControlSocket == nullptr) {
    ControlSocket = FUdpSocketBuilder(TEXT("MetaTeleopControl")).Build();
  }
  const TArray<uint8> Command = MetaTeleop::MakeSetRate(
      TEXT("finger_joints"), FMath::RoundToInt32(1000.0 / FMath::Max(1, Settings->RateHz)));
  int32 Sent = 0;
  ControlSocket->SendTo(
      Command.GetData(),
      Command.Num(),
      Sent,
      *FIPv4Endpoint(Quest, ControlPort).ToInternetAddr());
}

void USuperDexMetaTeleopPoseSource::LogStats(
    const MetaTeleop::FHand (&Hands)[2],
    double ElapsedSeconds) {
  int32 Packets, BadPackets;
  FString Sender;
  {
    FScopeLock Lock(&PacketLock);
    Packets = NumPackets;
    BadPackets = NumBadPackets;
    Sender = LastSender;
    NumPackets = 0;
    NumBadPackets = 0;
  }
  // Logs while packets arrive, and once when they stop.
  if (Packets == 0 && BadPackets == 0 && !bWasReceiving) {
    return;
  }
  bWasReceiving = Packets > 0;
  FString Line = FString::Printf(
      TEXT("%.1f packets/s from %s (%d bad)."),
      Packets / ElapsedSeconds,
      Sender.IsEmpty() ? TEXT("nobody") : *Sender,
      BadPackets);
  for (const ESuperDexHandedness Handedness :
       {ESuperDexHandedness::Left, ESuperDexHandedness::Right}) {
    const FSuperDexPose& Pose = PoseCache[HandIndex(Handedness)];
    if (!Pose.bIsTrackingEnabled) {
      Line += Handedness == ESuperDexHandedness::Left ? TEXT(" Left: -.") : TEXT(" Right: -.");
      continue;
    }
    double MeanAbsDof = 0.0;
    for (const double Dof : Pose.DofPositions) {
      MeanAbsDof += FMath::Abs(Dof) / FMath::Max(1, Pose.DofPositions.Num());
    }
    Line += FString::Printf(
        TEXT(" %s: wrist %s cm, scale %.2f, mean |joint| %.2f rad, tip errors %s cm."),
        Handedness == ESuperDexHandedness::Left ? TEXT("Left") : TEXT("Right"),
        *Pose.SkeletonRootToVrRoot.GetLocation().ToCompactString(),
        Pose.SkeletonRootToVrRoot.GetScale3D().X,
        MeanAbsDof,
        *TipErrors(Pose, Hands[HandIndex(Handedness)]));
  }
  UE_LOG(LogSuperDexMetaTeleop, Log, TEXT("%s"), *Line);
}

UWorld* USuperDexMetaTeleopPoseSource::GetTickableGameObjectWorld() const {
  return GetWorld();
}

ETickableTickType USuperDexMetaTeleopPoseSource::GetTickableTickType() const {
  return IsTemplate() ? ETickableTickType::Never : FTickableGameObject::GetTickableTickType();
}

bool USuperDexMetaTeleopPoseSource::IsTickable() const {
  return !IsTemplate();
}

bool USuperDexMetaTeleopPoseSource::IsTickableInEditor() const {
  return false;
}

void USuperDexMetaTeleopPoseSource::Tick(float DeltaTime) {
  if (NecessaryThreadId == InvalidThreadId) {
    NecessaryThreadId = FPlatformTLS::GetCurrentThreadId();
  }
  const double Now = FPlatformTime::Seconds();
  MetaTeleop::FHand Hands[2];
  {
    FScopeLock Lock(&PacketLock);
    if (Now - LastPacketSeconds < StaleSeconds) {
      Hands[0] = LatestHands[0];
      Hands[1] = LatestHands[1];
    }
  }

  FScopeLock Lock(&StateLock);
  for (const ESuperDexHandedness Handedness :
       {ESuperDexHandedness::Left, ESuperDexHandedness::Right}) {
    const MetaTeleop::FHand& Hand = Hands[HandIndex(Handedness)];
    FSuperDexPose& Cache = PoseCache[HandIndex(Handedness)];
    Cache = FSuperDexPose();
    Cache.SourceName = TEXT("MetaTeleop");
    Cache.Tags.Add(TEXT("MetaTeleop"));
    Cache.Tags.Add(Handedness == ESuperDexHandedness::Left ? TEXT("Left") : TEXT("Right"));
    if (!Hand.bTracked || !MakePose(Hand, Handedness, Cache)) {
      continue;
    }
    Cache.bIsTrackingEnabled = true;
    Cache.bIsTrackingConfident = Hand.bConfident;
    Cache.TrackingConfidence = Hand.bConfident ? 1.f : .5f;
  }

  if (Now >= NextControlSeconds) {
    NextControlSeconds = Now + ControlPeriodSeconds;
    SendSetRate();
  }
  if (Now - LastStatsSeconds >= StatsPeriodSeconds) {
    LogStats(Hands, Now - LastStatsSeconds);
    LastStatsSeconds = Now;
  }
}

TStatId USuperDexMetaTeleopPoseSource::GetStatId() const {
  RETURN_QUICK_DECLARE_CYCLE_STAT(USuperDexMetaTeleopPoseSource, STATGROUP_Tickables);
}
