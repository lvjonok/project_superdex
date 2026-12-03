#pragma once

#include "CoreMinimal.h"
#include "Engine/DeveloperSettings.h"

#include "SuperDexMetaTeleopPoseSourceSettings.generated.h"

/** Project settings of the SuperDex meta-teleop (Quest app hand stream) pose source. */
UCLASS(Config = Game, DefaultConfig, meta = (DisplayName = "SuperDex Meta Teleop Pose Source"))
class SUPERDEXMETATELEOPPOSESOURCE_API USuperDexMetaTeleopPoseSourceSettings
    : public UDeveloperSettings {
  GENERATED_BODY()

 public:
  /** Create the pose source in game worlds (and listen for the hand stream). Read at world start. */
  UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Network")
  bool bEnabled = true;

  /** Multicast group of the app's finger_joints channel. */
  UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Network")
  FString Group = TEXT("224.1.1.1");

  UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Network")
  int32 Port = 50002;

  /**
   * The Quest's IP. When set, the source asks the app for RateHz on its control channel (:50040)
   * every few seconds; when empty it sends nothing and the app streams at its default 30 Hz.
   */
  UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Network")
  FString QuestAddress;

  UPROPERTY(Config, EditAnywhere, BlueprintReadOnly, Category = "Network", meta = (ClampMin = 1))
  int32 RateHz = 60;

  virtual FName GetCategoryName() const override {
    return TEXT("Plugins");
  }
};
