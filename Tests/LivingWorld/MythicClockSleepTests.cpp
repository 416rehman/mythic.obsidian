#include "Misc/AutomationTest.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Components/CapsuleComponent.h"
#include "GAS/AttributeSets/Shared/MythicLifeComponent.h"
#include "GAS/MythicTagComponent.h"
#include "GameFramework/CharacterMovementComponent.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "Player/MythicPlayerController.h"
#include "Replication/MythicMassViewers.h"
#include "Settings/MythicClockSettings.h"
#include "Tests/Progression/MythicAbilityTestFixture.h"
#include "Tests/Progression/MythicAbilityWorldFixture.h"
#include "UObject/StrongObjectPtr.h"
#include "World/Camping/MythicCampComponent.h"
#include "World/Camping/MythicCampsiteSubsystem.h"
#include "World/Camping/MythicTags_Camping.h"
#include "World/Clock/MythicClockSubsystem.h"

namespace {
struct FMythicSleepFixture {
    TStrongObjectPtr<UGameInstance> Game{NewObject<UGameInstance>(GEngine)};
    const UMythicClockSettings *Settings = GetDefault<UMythicClockSettings>();
    UWorld *World = nullptr;
    UMythicClockSubsystem *Clock = nullptr;

    ~FMythicSleepFixture() { DestroyOwnedAbilityTestWorld(Game.Get()); }

    bool Open(FAutomationTestBase &Test) {
        Game->InitializeStandalone();
        World = Game->GetWorld();
        if (!Test.TestTrue(TEXT("the shipped authority world starts"), World && World->SetGameMode(FURL()))) return false;
        World->InitializeActorsForPlay(FURL());
        Clock = World->GetSubsystem<UMythicClockSubsystem>();
        return Test.TestTrue(TEXT("the server has an authored settle window"),
            Clock && Settings->SleepSettleSeconds > 0. && World->GetGameState());
    }

    AMythicPlayerState *Join() const {
        const auto *Mode = World->GetAuthGameMode();
        TSubclassOf<AMythicCharacter_Player> AvatarClass = Mode->DefaultPawnClass.Get();
        if (!AvatarClass) return nullptr;
        auto *Controller = World->SpawnActor<AMythicPlayerController>(Mode->PlayerControllerClass);
        auto *Player = Controller ? Controller->GetPlayerState<AMythicPlayerState>() : nullptr;
        if (!Player) return nullptr;
        Controller->SetPlayer(NewObject<ULocalPlayer>(GEngine));
        InitializeAbilityTestPlayer(Player, false);
        FActorSpawnParameters Spawn;
        Spawn.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
        const double Separation = 2. * AvatarClass.GetDefaultObject()->GetCapsuleComponent()->GetScaledCapsuleRadius();
        const FVector Position(Separation * World->GetNumPlayerControllers(), 0., 0.);
        auto *Avatar = World->SpawnActor<AMythicCharacter_Player>(AvatarClass, Position, FRotator::ZeroRotator, Spawn);
        if (!Avatar) return nullptr;
        Controller->Possess(Avatar);
        Avatar->GetCharacterMovement()->SetMovementMode(MOVE_Walking);
        return Controller->GetPawn() == Avatar ? Player : nullptr;
    }

    void Settle() const {
        Clock->SetTimespan(Settings->GetTimespan(Clock->GetWorldTime() + Settings->SleepSettleSeconds));
        World->Tick(LEVELTICK_All, 0.f);
    }

    static bool Sleeping(const AMythicPlayerState &Player) {
        return UMythicTagComponent::Has(Player.GetCombatComponent(), TAG_Status_Sleeping);
    }
};
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockSleepTogether, "Mythic.Clock.SleepTogether",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSleepTogether::RunTest(const FString &) {
    FMythicSleepFixture Server;
    if (!Server.Open(*this)) return false;
    auto *First = Server.Join();
    auto *Second = Server.Join();
    if (!TestTrue(TEXT("two players have distinct possessed bodies"), First && Second && First->GetPawn() != Second->GetPawn())) return false;
    const auto *Calendar = Server.Settings;
    const int32 Earlier = Server.Clock->NextLightHour();
    const int32 Later = Earlier == Calendar->DuskHour ? Calendar->DawnHour : Calendar->DuskHour;
    const int32 Before = Server.Clock->GetTimespan().GetHours();

    First->ServerSleepUntil(ETimespan::TicksPerDay / ETimespan::TicksPerHour);
    TestFalse(TEXT("a client cannot submit an absolute day or a time skip"), Server.Sleeping(*First));
    First->ServerSleepUntil(Later);
    Server.Settle();
    TestTrue(TEXT("one player dozes without advancing another player's day"),
        Server.Sleeping(*First) && !Server.Sleeping(*Second) && Server.Clock->GetTimespan().GetHours() == Before);

    Second->ServerSleepUntil(Earlier);
    if (!TestTrue(TEXT("the last request starts a settle window"), Server.Sleeping(*Second)
            && Server.Clock->GetTimespan().GetHours() == Before)) return false;
    const auto Start = Server.Clock->GetWorldTime();
    Server.Clock->SetPaused(true);
    Server.World->Tick(LEVELTICK_All, static_cast<float>(Calendar->SleepSettleSeconds));
    TestEqual(TEXT("a paused session does not spend the settle window"), Server.Clock->GetWorldTime(), Start);
    Server.Clock->SetPaused(false);
    Server.Settle();
    TestEqual(TEXT("the earliest wake hour wins across midnight"), Server.Clock->GetTimespan().GetHours(), Earlier);
    TestTrue(TEXT("only the due sleeper gets up"), Server.Sleeping(*First) && !Server.Sleeping(*Second));
    First->ServerWakeUp();
    TestFalse(TEXT("a dozing player can always get up"), Server.Sleeping(*First));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockSleepRoster, "Mythic.Clock.SleepRoster",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSleepRoster::RunTest(const FString &) {
    FMythicSleepFixture Server;
    if (!Server.Open(*this)) return false;
    auto *First = Server.Join();
    if (!TestNotNull(TEXT("the first player is ready"), First)) return false;
    const int32 Before = Server.Clock->GetTimespan().GetHours();
    const int32 Hour = Server.Clock->NextLightHour();
    First->ServerSleepUntil(Hour);
    auto *Newcomer = Server.Join();
    if (!TestNotNull(TEXT("a new player arrives while settling"), Newcomer)) return false;
    Server.Settle();
    TestTrue(TEXT("an awake joiner stops a pending skip"), Server.Sleeping(*First)
        && Server.Clock->GetTimespan().GetHours() == Before);
    Server.World->GetGameState()->RemovePlayerState(Newcomer);
    TestEqual(TEXT("leaving starts a fresh settle window"), Server.Clock->GetTimespan().GetHours(), Before);
    Server.Settle();
    TestTrue(TEXT("a departed player no longer blocks the night"),
        !Server.Sleeping(*First) && Server.Clock->GetTimespan().GetHours() == Hour);
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockSleepCancellation, "Mythic.Clock.SleepCancellation",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSleepCancellation::RunTest(const FString &) {
    FMythicSleepFixture Server;
    if (!Server.Open(*this)) return false;
    auto *Player = Server.Join();
    auto *Life = Player ? UMythicLifeComponent::FindHealthComponent(Player->GetPawn()) : nullptr;
    if (!TestNotNull(TEXT("the player uses the production Life component"), Life)) return false;
    const auto Hour = Server.Clock->NextLightHour();
    Player->ServerSleepUntil(Hour);
    if (!TestTrue(TEXT("the stationary player can sleep"), Server.Sleeping(*Player))) return false;
    Life->MarkInCombat();
    TestFalse(TEXT("entering combat wakes the player before a skip"), Server.Sleeping(*Player));
    Player->ServerSleepUntil(Hour);
    TestFalse(TEXT("the server refuses sleep in combat"), Server.Sleeping(*Player));
    Life->ClearInCombat();
    Player->ServerSleepUntil(Hour);
    TestTrue(TEXT("the player can sleep again after combat"), Server.Sleeping(*Player));
    Server.Clock->Restore(Server.Clock->GetWorldTime());
    TestFalse(TEXT("restore clears sleep, even at the same epoch"), Server.Sleeping(*Player));
    Server.Settle();
    TestTrue(TEXT("a cancelled deadline cannot advance the restored world"), Server.Clock->GetTimespan().GetHours() != Hour);
    Player->ServerSleepUntil(Hour);
    TestTrue(TEXT("sleep can start after restore"), Server.Sleeping(*Player));
    Player->GetPlayerController()->UnPossess();
    TestFalse(TEXT("a new body never inherits the old sleeper"), Server.Sleeping(*Player));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMythicClockSleepAmbush, "Mythic.Clock.SleepAmbush",
    EAutomationTestFlags_ApplicationContextMask | EAutomationTestFlags::ProductFilter)

bool FMythicClockSleepAmbush::RunTest(const FString &) {
    auto Fixture = MakeShared<FMythicSleepFixture>();
    auto &Server = *Fixture;
    if (!Server.Open(*this)) return false;
    auto *Player = Server.Join();
    auto *Companion = Server.Join();
    auto *Camps = Server.World->GetSubsystem<UMythicCampsiteSubsystem>();
    auto *Fire = Server.World->SpawnActor<AActor>();
    if (!TestTrue(TEXT("two players share an active campsite owner"), Player && Companion && Camps && Fire)) return false;
    if (!Server.World->HasBegunPlay()) Camps->OnWorldBeginPlay(*Server.World);
    auto *Piece = NewObject<UMythicCampComponent>(Fire);
    Piece->bCampAnchor = true;
    Piece->RegisterComponent();
    Camps->RegisterPiece(Piece);
    FMythicResolvedCamp Camp;
    if (!TestTrue(TEXT("the live camp can telegraph a hostile event"), Camps->GetCampAt(Player->GetPawn()->GetActorLocation(), Camp)
            && Camps->GetEventConfig().AmbushAssignment.IsValid() && !Camps->IsPacingRestPhase())) return false;
    const double Now = Server.Clock->GetWorldTime();
    const double Due = Now + Camps->GetEventConfig().TelegraphDelaySeconds;
    if (!TestTrue(TEXT("the telegraph spans the settle window"), Due > Now + Server.Settings->SleepSettleSeconds)) return false;
    Camps->TelegraphEvent(Camp, Camps->DangerTierAt(Camp.Center), true, Now);
    Player->ServerSleepUntil(Server.Clock->NextLightHour());
    Companion->ServerSleepUntil(Server.Clock->NextLightHour());
    // Advancing the Clock in the login frame would skip the first Mass capture of both players.
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Fixture, Player, Companion, Camps, Piece, Due, Joined = GFrameCounter] {
        if (Joined == GFrameCounter) return false;
        Fixture->Settle();
        TestEqual(TEXT("Both resting players are present in the shared view"), FMythicMassViewers::Read(*Fixture->World).NumPlayers(), 2);
        TestTrue(TEXT("the camp alarm interrupts the shared skip at its actual due time"),
            FMath::IsNearlyEqual(Fixture->Clock->GetWorldTime(), Due));
        TestTrue(TEXT("the nearest player wakes and the other still dozes"),
            !Fixture->Sleeping(*Player) && Fixture->Sleeping(*Companion));
        TestTrue(TEXT("the arrival consumes the original telegraph exactly once"), Camps->PendingEvents.IsEmpty());
        Camps->UnregisterPiece(Piece);
        return true;
    }));
    return true;
}

#endif
