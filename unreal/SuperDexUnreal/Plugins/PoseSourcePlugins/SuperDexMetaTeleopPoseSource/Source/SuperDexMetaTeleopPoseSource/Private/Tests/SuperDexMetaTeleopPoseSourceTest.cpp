#include "MetaTeleopProtocol.h"
#include "SuperDexOpenXRPoseSource.h"

#include "MochiArticulationBase.h"
#include "MochiConversions.h"
#include "MochiTypes.h"
#include "Skeletons/SuperDexSkeletonBots.h"
#include "Skeletons/SuperDexSkeleton_OpenXR.h"

#include "HeadMountedDisplayTypes.h"
#include "Math/RandomStream.h"
#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#define META_TELEOP_TEST_FLAGS (EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace {

/* Quaternions hold OpenXR (right-handed) rotations as raw (x, y, z, w), as in the OpenXR pose
 * source's tests. */

// UE's OpenXR plugin conversion (OpenXRCore.h ToFQuat, ToFVector at 100 units per meter).
FQuat XrToUnreal(const FQuat& Xr) {
  return FQuat(-Xr.Z, Xr.X, Xr.Y, -Xr.W);
}
FVector XrToUnreal(const FVector& Xr) {
  return FVector(-Xr.Z, Xr.X, Xr.Y) * 100.0;
}

// What Unity (Meta's OpenXR hand skeleton, Unity XR Hands) makes of OpenXR: Z flipped.
FQuat XrToUnity(const FQuat& Xr) {
  return FQuat(-Xr.X, -Xr.Y, Xr.Z, Xr.W);
}
FVector XrToUnity(const FVector& Xr) {
  return FVector(Xr.X, Xr.Y, -Xr.Z);
}

FQuat UnrealToBot(const FQuat& Unreal) {
  const TUnrealToMochiConverter<double> U2M(SuperDexSpace);
  const mochi::Real4 V = U2M.RotationToMochi(Unreal).ToReal4();
  return FQuat(V[0], V[1], V[2], V[3]);
}

double AngleBetween(const FQuat& A, const FQuat& B) {
  const FQuat D = A.Inverse() * B;
  return 2.0 * FMath::Atan2(FVector(D.X, D.Y, D.Z).Size(), FMath::Abs(D.W));
}

struct FWriter {
  TArray<uint8> Bytes;
  template <typename T>
  void Write(T Value) {
    Bytes.Append(reinterpret_cast<const uint8*>(&Value), sizeof(T));
  }
};

// meta_protocol.encode_finger_joints: joint j of a hand at (j, side, -j) cm-ish, rotation about Z.
TArray<uint8> MakePacket(uint16 NumJoints) {
  FWriter W;
  W.Write<uint8>(1);
  W.Write<int64>(123456789);
  W.Write<uint16>(0);
  for (int32 Side = 0; Side < 2; ++Side) {
    W.Write<uint16>(NumJoints);
    for (int32 Joint = 0; Joint < NumJoints; ++Joint) {
      const FQuat Q(FVector(0, 1, 0), 0.01 * Joint);
      for (const float V :
           {float(Joint), float(Side), float(-Joint), float(Q.X), float(Q.Y), float(Q.Z),
            float(Q.W)}) {
        W.Write<float>(V);
      }
    }
    W.Write<uint8>(Side == 1);
    W.Write<uint8>(1);
  }
  return W.Bytes;
}

} // namespace

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMetaTeleopDecodeTest,
    "SuperDexMetaTeleopPoseSource.DecodesFingerJoints",
    META_TELEOP_TEST_FLAGS)

bool FMetaTeleopDecodeTest::RunTest(const FString& Parameters) {
  const TArray<uint8> Packet = MakePacket(MetaTeleop::NumJoints);
  TestEqual(TEXT("Packet size, as meta_protocol says"), Packet.Num(), 1475);
  MetaTeleop::FHand Left, Right;
  if (!TestTrue(TEXT("Decoded"), MetaTeleop::DecodeFingerJoints(Packet, Left, Right))) {
    return false;
  }
  TestFalse(TEXT("Left tracked"), Left.bTracked);
  TestTrue(TEXT("Right tracked"), Right.bTracked);
  TestTrue(TEXT("Right confident"), Right.bConfident);
  TestEqual(TEXT("Joints"), Right.Locations.Num(), MetaTeleop::NumJoints);
  // Unity (7, 1, -7) m -> Unreal (z, x, y) * 100.
  TestEqual(TEXT("Right joint 7"), Right.Locations[7], FVector(-700, 700, 100));
  TestEqual(TEXT("Left joint 7"), Left.Locations[7], FVector(-700, 700, 0));
  // A rotation about Unity's up (+Y) is one about Unreal's up (+Z), by the same angle.
  TestTrue(
      TEXT("Rotation axis"),
      Right.Rotations[20].GetRotationAxis().Equals(FVector::UpVector, 1e-5) &&
          FMath::IsNearlyEqual(Right.Rotations[20].GetAngle(), 0.2, 1e-5));

  TArray<uint8> BadVersion = Packet;
  BadVersion[0] = 2;
  TestFalse(TEXT("Bad version"), MetaTeleop::DecodeFingerJoints(BadVersion, Left, Right));
  TestFalse(
      TEXT("Short"),
      MetaTeleop::DecodeFingerJoints(
          TConstArrayView<uint8>(Packet.GetData(), Packet.Num() - 1), Left, Right));
  TestFalse(TEXT("Not 26 joints"), MetaTeleop::DecodeFingerJoints(MakePacket(25), Left, Right));

  // meta_protocol.build_set_rate("finger_joints", 16)
  const TArray<uint8> Expected = {1,   1,   13,  0,   102, 105, 110, 103, 101, 114, 95,
                                  106, 111, 105, 110, 116, 115, 16,  0,   0,   0};
  TestEqual(TEXT("SET_RATE"), MetaTeleop::MakeSetRate(TEXT("finger_joints"), 16), Expected);
  return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FMetaTeleopFrameTest,
    "SuperDexMetaTeleopPoseSource.UnityJointsAreWhatUnrealOpenXRReports",
    META_TELEOP_TEST_FLAGS)

bool FMetaTeleopFrameTest::RunTest(const FString& Parameters) {
  FRandomStream Rng(3);
  for (int32 Trial = 0; Trial < 64; ++Trial) {
    const FQuat Xr(Rng.GetUnitVector(), Rng.FRandRange(-PI, PI));
    const FVector P = Rng.GetUnitVector() * Rng.FRandRange(0.1, 2.0);
    TestTrue(
        FString::Printf(TEXT("Trial %d rotation"), Trial),
        AngleBetween(MetaTeleop::UnityToUnrealRotation(XrToUnity(Xr)), XrToUnreal(Xr)) < 1e-6);
    TestTrue(
        FString::Printf(TEXT("Trial %d location"), Trial),
        MetaTeleop::UnityToUnrealLocation(XrToUnity(P)).Equals(XrToUnreal(P), 1e-9));
  }

  // The bots' joint positions come back through Unity on both hands: not mirrored, flexing the
  // same way.
  for (const ESuperDexHandedness Handedness :
       {ESuperDexHandedness::Left, ESuperDexHandedness::Right}) {
    UMochiArticulationBase* Bot = GetSkeletonBot_OpenXR(Handedness);
    if (!TestNotNull(TEXT("Bot"), Bot)) {
      continue;
    }
    constexpr int32 NumBones = static_cast<int32>(ESuperDexBone_OXR::Count);
    for (int32 Trial = 0; Trial < 8; ++Trial) {
      TArray<double> Expected;
      Expected.SetNum(Bot->GetNumDofs());
      for (double& Position : Expected) {
        Position = Rng.FRandRange(-0.5, 0.5);
      }
      TArray<FTransform> LinkToParent;
      if (!TestTrue(TEXT("FK"), Bot->ComputeLinkToParentTransforms(Expected, LinkToParent))) {
        return false;
      }
      TArray<FQuat> BoneWorld;
      BoneWorld.SetNum(NumBones);
      TArray<FQuat> Rotations;
      Rotations.SetNum(EHandKeypointCount);
      for (int32 Bone = 0; Bone < NumBones; ++Bone) {
        const ESuperDexBone_OXR Parent = SuperDexBoneParents_OXR[Bone];
        const FQuat Local = UnrealToBot(LinkToParent[Bone].GetRotation());
        BoneWorld[Bone] = Parent == ESuperDexBone_OXR::Invalid
            ? Local
            : BoneWorld[static_cast<int32>(Parent)] * Local;
        Rotations[GetXrHandJointOfBone_OXR(static_cast<ESuperDexBone_OXR>(Bone))] =
            MetaTeleop::UnityToUnrealRotation(XrToUnity(BoneWorld[Bone]));
      }
      FSuperDexPose Pose;
      if (!TestTrue(
              TEXT("Converted"),
              USuperDexOpenXRPoseSource::ConvertHandKeypointsToPose(
                  Rotations, FVector::ZeroVector, Handedness, Pose)) ||
          !TestEqual(TEXT("DOFs"), Pose.DofPositions.Num(), Expected.Num())) {
        continue;
      }
      for (int32 Dof = 0; Dof < Expected.Num(); ++Dof) {
        TestNearlyEqual(
            FString::Printf(TEXT("Trial %d DOF %d"), Trial, Dof),
            Pose.DofPositions[Dof],
            Expected[Dof],
            1e-4);
      }
    }
  }
  return true;
}

#undef META_TELEOP_TEST_FLAGS

#endif // WITH_DEV_AUTOMATION_TESTS
