#include "Misc/AutomationTest.h"
#include "Engine/World.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Kismet/GameplayStatics.h"
#include "Misc/ScopeExit.h"
#include "Serialization/MemoryWriter.h"
#include "Subsystem/SaveSystem/MythicSaveGame.h"
#include "Subsystem/SaveSystem/World/MythicWorldSections.h"
#include "Tasks/Task.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/LivingWorld/LivingWorldSubsystem.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicPersistenceSlotEnvelopeTest,
    "Mythic.Persistence.SlotEnvelope", EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicPersistenceSlotEnvelopeTest::RunTest(const FString &) {
    TStrongObjectPtr<UGameInstance> Game(NewObject<UGameInstance>(GEngine));
    Game->InitializeStandalone();
    ON_SCOPE_EXIT { DestroyOwnedAbilityTestWorld(Game.Get()); };
    auto *World = Game->GetWorld();
    if (!TestTrue(TEXT("the shipped authority starts"), World && World->SetGameMode(FURL()))) return false;
    World->InitializeActorsForPlay(FURL());
    auto *Living = Game->GetWorld()->GetSubsystem<UMythicLivingWorldSubsystem>();
    if (!TestTrue(TEXT("LivingWorld registered"), Living && Living->IsSystemActive())) return false;
    auto *Save = NewObject<UMythicSaveGame>();
    auto &Data = Save->WorldData;
    const double GatherStart = FPlatformTime::Seconds();
    auto Captured = Living->CaptureLivingWorld();
    if (!TestTrue(TEXT("the authority detached all sections"), Captured.IsValid())) return false;
    if (!TestTrue(TEXT("the actor owner captured"), FSerializedWorldActorHelper::SerializeAll(World, {}, Data.SavedActors))) {
        return false;
    }
    const double GatherSeconds = FPlatformTime::Seconds() - GatherStart;
    const double EncodeStart = FPlatformTime::Seconds();
    {
        FMemoryWriter Writer(Data.LivingWorldBlob);
        if (!TestTrue(TEXT("the simulation archive is populated"),
                      Captured->Serialize(Writer) && !Data.LivingWorldBlob.IsEmpty())) return false;
    }
    const double EncodeSeconds = FPlatformTime::Seconds() - EncodeStart;

    // Measure one full UE pass as a conservative comparison. The former checksum path also made a second pass.
    TArray<uint8> Plain;
    const double FullStart = FPlatformTime::Seconds();
    if (!TestTrue(TEXT("stock UE archive"), UGameplayStatics::SaveGameToMemory(Save, Plain))) return false;
    const double FullSeconds = FPlatformTime::Seconds() - FullStart;
    TestNull(TEXT("a bare UE archive cannot bypass the envelope"), UMythicSaveGame::ReadFrame(Plain));

    TArray<uint8> Frame;
    const double CaptureStart = FPlatformTime::Seconds();
    if (!TestTrue(TEXT("capture tagged metadata"), Save->CaptureArchive(Frame))) return false;
    const double CaptureSeconds = FPlatformTime::Seconds() - CaptureStart;
    const int32 TaggedBytes = Frame.Num();
    const int32 BlobBytes = Data.LivingWorldBlob.Num();
    TestTrue(TEXT("the game thread avoids copying the complete simulation payload"),
             TaggedBytes > 0 && Plain.Num() - TaggedBytes >= BlobBytes);
    TArray<uint8> WorkerFrame = Frame;
    double WorkerSeconds = 0.;
    auto Worker = UE::Tasks::Launch(UE_SOURCE_LOCATION, [Captured, &WorkerFrame, &WorkerSeconds]() {
        const double Start = FPlatformTime::Seconds();
        if (!UMythicSaveGame::SerializeFrame(WorkerFrame, Captured.Get())) WorkerFrame.Reset();
        WorkerSeconds = FPlatformTime::Seconds() - Start;
    });
    const double SealStart = FPlatformTime::Seconds();
    const bool bSealed = UMythicSaveGame::SealFrame(Frame, Data.LivingWorldBlob);
    const double SealSeconds = FPlatformTime::Seconds() - SealStart;
    Worker.Wait();
    if (!TestTrue(TEXT("the worker emits the same sealed bytes"), bSealed && WorkerFrame == Frame)) return false;
    const double ReadStart = FPlatformTime::Seconds();
    auto *Restored = UMythicSaveGame::ReadFrame(Frame);
    const double ReadSeconds = FPlatformTime::Seconds() - ReadStart;
    if (!TestNotNull(TEXT("the frame decodes"), Restored)) return false;
    AddInfo(FString::Printf(TEXT("SlotEnvelope actors=%d blob_bytes=%d full_bytes=%d capture_bytes=%d "
                                 "frame_bytes=%d gather_s=%.6f full_ue_s=%.6f capture_s=%.6f seal_s=%.6f read_s=%.6f "
                                 "native_encode_s=%.6f worker_s=%.6f frozen_bytes=%d"),
                            Data.SavedActors.Num(), BlobBytes, Plain.Num(), TaggedBytes, Frame.Num(),
                            GatherSeconds, FullSeconds, CaptureSeconds, SealSeconds, ReadSeconds,
                            EncodeSeconds, WorkerSeconds, Captured->Frozen.Num()));
    TestTrue(TEXT("the entire LivingWorld snapshot survived"),
             Restored->WorldData.LivingWorldBlob == Data.LivingWorldBlob);
    FName Diagnostic;
    TestTrue(TEXT("the restored blob passes the owning domain's preflight"),
             Living->PreflightLoadLivingWorld(Restored->WorldData.LivingWorldBlob, Diagnostic));
    TestEqual(TEXT("actor rows survived"), Restored->WorldData.SavedActors.Num(), Data.SavedActors.Num());

    for (const int32 Index : {0, TaggedBytes, TaggedBytes + BlobBytes, Frame.Num() - 1}) {
        Frame[Index] ^= 1;
        TestNull(TEXT("mutations to the UE header, blob, lengths or hash all reject"), UMythicSaveGame::ReadFrame(Frame));
        Frame[Index] ^= 1;
    }
    Frame.Pop(EAllowShrinking::No);
    TestNull(TEXT("a truncated frame is rejected"), UMythicSaveGame::ReadFrame(Frame));
    return true;
}

#endif
