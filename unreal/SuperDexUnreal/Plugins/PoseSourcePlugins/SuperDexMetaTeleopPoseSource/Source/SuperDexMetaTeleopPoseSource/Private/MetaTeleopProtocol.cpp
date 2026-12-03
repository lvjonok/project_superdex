#include "MetaTeleopProtocol.h"

namespace MetaTeleop {

namespace {

constexpr uint8 ProtocolVersion = 1;
constexpr int32 HeaderSize = 1 + 8 + 2;
constexpr int32 JointSize = 7 * 4;
constexpr int32 HandSize = 2 + NumJoints * JointSize + 2;
constexpr uint8 ControlSetRate = 0x01;

struct FReader {
  TConstArrayView<uint8> Data;
  int32 Offset = 0;

  template <typename T>
  T Read() {
    T Value;
    FMemory::Memcpy(&Value, Data.GetData() + Offset, sizeof(T));
    Offset += sizeof(T);
    return Value;
  }
};

bool ReadHand(FReader& Reader, FHand& OutHand) {
  if (Reader.Read<uint16>() != NumJoints) {
    return false;
  }
  OutHand.Locations.SetNum(NumJoints);
  OutHand.Rotations.SetNum(NumJoints);
  for (int32 Joint = 0; Joint < NumJoints; ++Joint) {
    float V[7];
    for (float& Value : V) {
      Value = Reader.Read<float>();
    }
    OutHand.Locations[Joint] = UnityToUnrealLocation(FVector(V[0], V[1], V[2]));
    OutHand.Rotations[Joint] = UnityToUnrealRotation(FQuat(V[3], V[4], V[5], V[6]));
  }
  OutHand.bTracked = Reader.Read<uint8>() != 0;
  OutHand.bConfident = Reader.Read<uint8>() != 0;
  return true;
}

} // namespace

FVector UnityToUnrealLocation(const FVector& UnityMeters) {
  return FVector(UnityMeters.Z, UnityMeters.X, UnityMeters.Y) * 100.0;
}

FQuat UnityToUnrealRotation(const FQuat& Unity) {
  return FQuat(Unity.Z, Unity.X, Unity.Y, Unity.W).GetNormalized();
}

bool DecodeFingerJoints(TConstArrayView<uint8> Packet, FHand& OutLeft, FHand& OutRight) {
  if (Packet.Num() < HeaderSize + 2 * HandSize || Packet[0] != ProtocolVersion) {
    return false;
  }
  FReader Reader{Packet, HeaderSize};
  return ReadHand(Reader, OutLeft) && ReadHand(Reader, OutRight);
}

TArray<uint8> MakeSetRate(const FString& ChannelId, int32 IntervalMs) {
  const FTCHARToUTF8 Id(*ChannelId);
  const uint16 IdLength = static_cast<uint16>(Id.Length());
  TArray<uint8> Bytes = {ProtocolVersion, ControlSetRate};
  Bytes.Append(reinterpret_cast<const uint8*>(&IdLength), sizeof(IdLength));
  Bytes.Append(reinterpret_cast<const uint8*>(Id.Get()), IdLength);
  Bytes.Append(reinterpret_cast<const uint8*>(&IntervalMs), sizeof(IntervalMs));
  return Bytes;
}

} // namespace MetaTeleop
