
#pragma once

#include "CoreMinimal.h"
#include "CommonActivatableWidget.h"
#include "GameplayTagContainer.h"
#include "MythicActivatableWidget.h"
#include "MythicHUDSalience.h"
#include "Blueprint/UserWidgetPool.h"
#include "MythicHUDLayout.generated.h"

DECLARE_MULTICAST_DELEGATE_OneParam(FOnHUDRevealChanged, bool);

class UMythicMenuShell;
class UMythicDialoguePanel;
class UMythicContainerMenuWidget;
class UMythicNameplateLayer;
class UMythicCombatUtilityOverlay;
class UMythicGameplayWheel;
class UOverlay;
class UNamedSlot;
class UCommonUIActionRouterBase;
struct FMythicContainerVisit;

struct FMythicHUDReading {
    EMythicHUDSalience Want;
    bool bReveal;

    EMythicHUDSalience Salience() const { return bReveal ? EMythicHUDSalience::Lit : Want; }
};

USTRUCT(BlueprintType)
struct FMythicHUDElementRule {
    GENERATED_BODY()

    /** Action leaves momentary tools such as the aiming reticle outside optional readouts. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD")
    EMythicHUDGroup Group = EMythicHUDGroup::Action;

    /** Where it sits when nothing is happening. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD")
    EMythicHUDSalience Resting = EMythicHUDSalience::Hidden;

    /** Where it goes while the player is in a fight (GAS.State.InCombat). */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD")
    EMythicHUDSalience InCombat = EMythicHUDSalience::Hidden;

    /** Seconds a relevant change stays visible. Zero leaves the element under manual control. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD", meta = (ClampMin = "0.0"))
    float ActivityHoldSeconds = 4.0f;

    /** Reveal with the navigation glance. Turn off for tools only used during an action, such as aiming. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD")
    bool bShowOnRequest = true;

    FMythicHUDReading Resolve(EMythicHUDSalience Context, EMythicHUDMode Mode, bool bGlance, bool bEssential) const {
        if (Mode == EMythicHUDMode::Off) return {bEssential ? Context : EMythicHUDSalience::Hidden, false};
        return {Context, bShowOnRequest && (bGlance || Mode == EMythicHUDMode::Always)};
    }
};

USTRUCT(BlueprintType)
struct FMythicHUDElementBinding {
    GENERATED_BODY()

    /** Name of the widget inside this HUD. Resolved once on init; a name that matches nothing is skipped. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD")
    FName WidgetName;

    /** Contextual resting, combat, and activity-hold behavior applied to the named HUD widget. */
    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "HUD")
    FMythicHUDElementRule Rule;
};

UCLASS(Abstract, BlueprintType, Blueprintable)
class MYTHIC_API UMythicHUDLayout : public UMythicActivatableWidget {
    GENERATED_BODY()
    friend class UMythicControlsComponent;

public:
    UMythicHUDLayout(const FObjectInitializer &ObjectInitializer);

    /** Push a station or trader screen after its owning player and inventory have been assigned. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|Interaction")
    static void PresentInteractionMenu(UMythicActivatableWidget *Menu);

    void NativeOnInitialized() override;
    void ReleaseSlateResources(bool bReleaseChildren) override;
    virtual void NativeDestruct() override;
    virtual TOptional<FUIInputConfig> GetDesiredInputConfig() const override;
    virtual UWidget* NativeGetDesiredFocusTarget() const override { return nullptr; }

    /** Opens the window that fits what the player opened. */
    void OpenContainerMenu(const FMythicContainerVisit &Visit);

    /** Loaded with the local HUD, before a conversation can open. */
    UPROPERTY(EditDefaultsOnly, Category = "Menu")
    TSubclassOf<UMythicDialoguePanel> DialoguePanelClass;

    /** Public so Mythic.OpenMenu Escape can reach it; a UI change that cannot be opened cannot be checked. */
    void HandleEscapeAction();

protected:

    /** Screen opened by the system menu control when no other menu needs closing. */
    UPROPERTY(EditDefaultsOnly)
    TSoftClassPtr<UCommonActivatableWidget> EscapeMenuClass;

    /** The window that opens over a chest or any other plain container. */
    UPROPERTY(EditDefaultsOnly, Category = "Menu")
    TSubclassOf<UMythicContainerMenuWidget> StorageMenuClass;

    /** The window that opens over a market stall. It lists what the vendor sells and what they pay. */
    UPROPERTY(EditDefaultsOnly, Category = "Menu")
    TSubclassOf<UMythicContainerMenuWidget> VendorMenuClass;

    /** The window that opens over a player's own stall. It lists their goods on sale and what else they could sell. Other players see the market stall window. */
    UPROPERTY(EditDefaultsOnly, Category = "Menu")
    TSubclassOf<UMythicContainerMenuWidget> OwnStallMenuClass;

    /** The window that opens at a crafting station. It lists what can be made there and the player's own orders. */
    UPROPERTY(EditDefaultsOnly, Category = "Menu")
    TSubclassOf<UMythicContainerMenuWidget> StationMenuClass;

    // ---- Tabbed menu shell ----
    /** The one screen behind Inventory, Character, Proficiencies, Map and the rest. */
    UPROPERTY(EditDefaultsOnly, Category = "Menu")
    TSubclassOf<UMythicMenuShell> MenuShellClass;

public:
    /** Open the shell on a page, or switch pages if it is already up. Public: the pause screen's Settings row
     *  goes through here too, so there is one way into the menu. */
    UFUNCTION(BlueprintCallable, Category = "Menu")
    void OpenMenuOnPage(FName PageId);

protected:

    /** Park the shared pack here while neither the character nor a counter needs it. */
    UPROPERTY(BlueprintReadOnly, Category = "Menu", meta = (BindWidgetOptional))
    TObjectPtr<UNamedSlot> InventorySlot;

    UPROPERTY(meta = (BindWidget))
    TObjectPtr<class UMythicHudBannerWidget> HudBanner;

    /**
     * Optional HUD-owned slot for the one local-player nameplate layer. The Blueprint supplies layout/z-order; C++
     * creates at most one configured layer after the HUD exists. Null safely disables nameplates for that HUD.
     */
    UPROPERTY(BlueprintReadOnly, Category = "World Presentation", meta = (BindWidgetOptional))
    TObjectPtr<UNamedSlot> WorldOverlaySlot;

    /** Native/Blueprint layer class created once inside WorldOverlaySlot; null leaves the slot intentionally empty. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "World Presentation")
    TSubclassOf<UMythicNameplateLayer> NameplateLayerClass;

    /** Passive signals for this local player's party. Use the same overlay for every gameplay camera. */
    UPROPERTY(EditDefaultsOnly, BlueprintReadOnly, Category = "World Presentation")
    TSubclassOf<UMythicCombatUtilityOverlay> PartySignalsClass;

    /** Returns the live local-player layer, or null when the HUD has no slot/class or creation failed. */
    UFUNCTION(BlueprintPure, Category = "World Presentation")
    UMythicNameplateLayer *GetNameplateLayer() const { return NameplateLayer; }

public:
    /** The current menu borrows both the player's pack and its live selection. */
    UFUNCTION(BlueprintCallable, Category = "Menu")
    UWidget *BorrowInventoryWidget();

    /** Put the borrowed widget back in the HUD, closed. */
    UFUNCTION(BlueprintCallable, Category = "Menu")
    void ReturnInventoryWidget(UWidget *Widget);


    /** Start driving this element's opacity. Idempotent; a second call just updates the entry. */
    UFUNCTION(BlueprintCallable, Category = "HUD")
    void RegisterHUDElement(UWidget *Element, EMythicHUDSalience InitialSalience = EMythicHUDSalience::Hidden,
        EMythicHUDGroup Group = EMythicHUDGroup::Action);

    /** Stop driving it and leave it as it is. Elements MUST call this on destruct. */
    UFUNCTION(BlueprintCallable, Category = "HUD")
    void UnregisterHUDElement(UWidget *Element);

    /** The element's own state changed and it now wants to be seen more, or less. Cheap; call it on any state edge. */
    UFUNCTION(BlueprintCallable, Category = "HUD")
    void SetElementSalience(UWidget *Element, EMythicHUDSalience Salience, bool bEssential = false);

    void SetElementDimTint(UWidget *Element, float DimTint);

    EMythicHUDSalience GetElementSalience(const UWidget *Element) const;

    /** True when the player has asked to see every available readout. */
    UFUNCTION(BlueprintPure, Category = "HUD")
    bool IsHUDRevealed() const { return ShouldRevealEverything(); }

    FOnHUDRevealChanged OnHUDRevealChanged;

    /** Briefly reveal an element for a specific player action or objective update. */
    UFUNCTION(BlueprintCallable, Category = "HUD")
    void PokeElement(UWidget *Element);

    /** Same, by the name used in ContextualElements, so a Blueprint does not have to hold a widget reference. */
    UFUNCTION(BlueprintCallable, Category = "HUD")
    void PokeElementByName(FName WidgetName);

    /** Name lookup that descends into child user widgets, which GetWidgetFromName does not. */
    UWidget *FindNamedWidgetDeep(FName WidgetName) const;

protected:
    void HandleMenuAction();

    /**
     * The contextual HUD, as a list. Add an element here and it starts obeying the rules; no code, no subclass.
     * Elements that manage their own salience (the vitals) are deliberately absent.
     */
    UPROPERTY(EditDefaultsOnly, Category = "HUD")
    TArray<FMythicHUDElementBinding> ContextualElements;

    /**
     * What Dim actually means: a multiplier on the element's own ink, NOT an opacity. A dim element stays fully
     * opaque and just goes dark, so it keeps its own ground and reads the same over a night field and a dawn sky.
     * Driving this as alpha instead made the whole HUD vanish against a bright horizon.
     */
    UPROPERTY(EditDefaultsOnly, Category = "HUD", meta = (ClampMin = "0.0", ClampMax = "1.0"))
    float DimOpacity = 0.45f;

    /** Fast in, slow out: arriving late costs the player information; leaving fast is what reads as twitchy. */
    UPROPERTY(EditDefaultsOnly, Category = "HUD", meta = (ClampMin = "0.1"))
    float SalienceFadeInSpeed = 6.0f;

    /** Slow semantic fade-out speed used after an element's attention window has elapsed. */
    UPROPERTY(EditDefaultsOnly, Category = "HUD", meta = (ClampMin = "0.1"))
    float SalienceFadeOutSpeed = 1.7f;

private:
    void HandleGameplayInputConfig(FUIInputConfig Config);
    TWeakObjectPtr<UCommonUIActionRouterBase> BoundInputRouter;
    FDelegateHandle InputConfigHandle;

    UPROPERTY(Transient)
    TWeakObjectPtr<UMythicMenuShell> ActiveMenuShell;

    UPROPERTY(Transient) FUserWidgetPool WorldLayers{*this};

    /** Runtime layer owned by WorldOverlaySlot; never persisted and never shared across split-screen local players. */
    UPROPERTY(Transient)
    TObjectPtr<UMythicNameplateLayer> NameplateLayer;

    /** Stack preserves the existing nameplate child and owns the passive ping sibling. */
    UPROPERTY(Transient) TObjectPtr<UOverlay> WorldOverlayStack;
    UPROPERTY(Transient) TObjectPtr<UMythicCombatUtilityOverlay> CombatUtilityOverlay;
    UPROPERTY(Transient) TObjectPtr<UMythicGameplayWheel> GameplayWheel;


    struct FMythicHUDElementState {
        TWeakObjectPtr<UWidget> Widget;
        EMythicHUDSalience Want = EMythicHUDSalience::Hidden;

        bool bEssential = false;
        bool bHasRule = false;
        FMythicHUDElementRule Rule;

        double ActivityUntil = 0.0;

        float DimTintOverride = -1.0f;
    };

    TArray<FMythicHUDElementState> HUDElements;

    FTimerHandle SalienceTimer;

    FTimerHandle CombatBindTimer;

    bool bHUDRevealed = false;
    bool bInCombat = false;
    bool bDowned = false;
    bool bDead = false;
    int32 CombatBindAttempts = 0;

    void SetSalienceTicking(bool bEnabled);

    void HandleAccessibilityChanged();
    FDelegateHandle AccessibilityHandle;
    void TickSalience(float DeltaSeconds);
    void HandleRevealHUD();

    void BindContextualElements();

    void BindCombatState();
    void InterruptReading();
    void HandleCombatTagChanged(const FGameplayTag Tag, int32 NewCount);

    bool ApplyRules();

    bool ShouldRevealEverything() const;
    bool YieldContextualElements() const;

    FMythicHUDReading ResolveSalience(const FMythicHUDElementState &State) const;

    // The accessibility HUD-opacity cap every salience level multiplies by.
    static float AccessibilityHUDOpacity();

    FMythicHUDElementState *FindElementState(const UWidget *Element);
};
