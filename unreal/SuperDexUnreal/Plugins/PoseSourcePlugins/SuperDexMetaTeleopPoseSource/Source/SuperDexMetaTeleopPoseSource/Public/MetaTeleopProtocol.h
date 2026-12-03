#pragma once

#include "CoreMinimal.h"

/**
 * The meta-teleop Quest app's finger_joints channel (see meta_protocol.py in yubi-arm-teleop),
 * little-endian:
 *   header  u8 version (1) | i64 ticks | u16 payload length
 *   hand    u16 n (26) | n x {f32 pos xyz | f32 rot xyzw} | u8 tracked | u8 confidence (0 low, 1 high)
 * left hand, then right. Joints are in OpenXR (XrHandJointEXT) order, in the app's Unity tracking
 * space: left-handed, +Y up, +Z forward, +X right, meters.
 *
 * Unity to Unreal (left-handed, +Z up, +X forward, +Y right) is the axis permutation
 * P: (x, y, z) -> (z, x, y). It is a proper rotation (both frames are left-handed), so a joint
 * rotation R becomes P R P^T, i.e. the quaternion's vector part permutes the same way:
 * (qx, qy, qz, qw) -> (qz, qx, qy, qw).
 *
 * The app reads Meta's OpenXR hand skeleton, which Unity gets from OpenXR by flipping Z:
 * F = diag(1, 1, -1), so p_unity = F p_xr and R_unity = F R_xr F. Then P F: (x, y, z) -> (-z, x, y)
 * is exactly B, the basis change UE's OpenXR plugin applies, so the joints come out as UE's OpenXR
 * plugin reports them (B R_xr B^T) and the OpenXR pose source's helpers apply unchanged.
 */
namespace MetaTeleop {

constexpr int32 NumJoints = 26;

struct FHand {
  /** EHandKeypoint order, in Unreal tracking space [cm]. */
  TArray<FVector> Locations;
  TArray<FQuat> Rotations;
  bool bTracked = false;
  bool bConfident = false;
};

FVector UnityToUnrealLocation(const FVector& UnityMeters);

FQuat UnityToUnrealRotation(const FQuat& Unity);

/** Decodes a finger_joints packet. Returns false, leaving the hands unspecified, if it is not one. */
bool DecodeFingerJoints(TConstArrayView<uint8> Packet, FHand& OutLeft, FHand& OutRight);

/** The control channel's SET_RATE command for a channel; IntervalMs <= 0 restores the app default. */
TArray<uint8> MakeSetRate(const FString& ChannelId, int32 IntervalMs);

} // namespace MetaTeleop
