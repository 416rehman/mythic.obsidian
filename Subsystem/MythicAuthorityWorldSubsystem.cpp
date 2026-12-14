#include "Subsystem/MythicAuthorityWorldSubsystem.h"
#include "UObject/Package.h"

#include "Engine/World.h"
#include "GameMapsSettings.h"

bool UMythicAuthorityWorldSubsystem::DoesSupportWorldType(EWorldType::Type WorldType) const {
    return WorldType == EWorldType::Game || WorldType == EWorldType::PIE;
}

bool UMythicAuthorityWorldSubsystem::ShouldCreateSubsystem(UObject *Outer) const {
    const UWorld *World = Cast<UWorld>(Outer);
    return World && Super::ShouldCreateSubsystem(Outer) && World->GetNetMode() != NM_Client
        && IsPlayMap(*World) && ShouldCreateAuthoritySubsystem(*World);
}

bool UMythicAuthorityWorldSubsystem::IsPlayMap(const UWorld &World) {
    // GameMode has not spawned yet. The client default map is the shell even in standalone play.
    const FSoftObjectPath Menu(UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Client));
    const FSoftObjectPath Play(UGameMapsSettings::GetGameDefaultMap(EDefaultMapRequestType::Server));
    return Menu.IsNull() || Menu.GetLongPackageFName() == Play.GetLongPackageFName()
        || UWorld::RemovePIEPrefix(World.GetPackage()->GetName()) != Menu.GetLongPackageName();
}
