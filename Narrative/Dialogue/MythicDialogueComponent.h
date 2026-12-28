
#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "GameplayTagContainer.h"
#include "World/Entity/MythicEntityId.h"
#include "World/Entity/MythicEntityPresentationTypes.h"
#include "MythicDialogueComponent.generated.h"

class UMythicContextActionDefinition;
class UMythicDialogueGraph;
struct FMythicDialogueNode;
class UMythicNarrativeImportSubsystem;
class AMythicPlayerState;
class UMythicDialoguePanel;

USTRUCT(BlueprintType)
struct FMythicDialogueClientNode {
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    FString NodeId;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    FGameplayTag Speaker;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    FText SpeakerName;

    /** Public body and generation for the current listener. A stale body leaves the normal view intact. */
    UPROPERTY()
    FMythicEntityPresentationInstance PublicSpeaker;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    FText Line;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    FText Feedback;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    int32 Revision = 0;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    TArray<FText> ChoiceTexts;

    UPROPERTY(BlueprintReadOnly, Category = "Dialogue")
    bool bActive = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FMythicOnDialogueNodeChanged, const FMythicDialogueClientNode &, Node);
DECLARE_DYNAMIC_MULTICAST_DELEGATE(FMythicOnDialogueEnded);

UCLASS(ClassGroup = (Mythic), meta = (BlueprintSpawnableComponent))
class MYTHIC_API UMythicDialogueComponent : public UActorComponent {
    GENERATED_BODY()

public:
    UMythicDialogueComponent();

    bool TryStartDialogue(const FMythicEntityId &Speaker, FGameplayTag Named, FGameplayTag Role,
                          FGameplayTag Faction, const FText &Name, TFunctionRef<FText()> Greeting);

    UFUNCTION(Server, Reliable, WithValidation, BlueprintCallable, Category = "Dialogue")
    void ServerPickChoice(int32 ReplyIndex, int32 Revision);

    UFUNCTION(Server, Reliable, BlueprintCallable, Category = "Dialogue")
    void ServerEndDialogue(int32 Revision);


    UFUNCTION(BlueprintPure, Category = "Dialogue")
    const FMythicDialogueClientNode &GetCurrentNode() const { return ClientNode; }

    UFUNCTION(BlueprintPure, Category = "Dialogue")
    bool IsDialogueActive() const { return ClientNode.bActive; }

    bool IsSpeakingTo(const FMythicEntityId &Id) const { return ClientNode.bActive && ActiveNpcId == Id; }

    /** Shows the replies again when the speaker can be asked for something else by now. A story keeps its own. */
    void Refresh();

    UPROPERTY(BlueprintAssignable, Category = "Dialogue")
    FMythicOnDialogueNodeChanged OnDialogueNodeChanged;

    UPROPERTY(BlueprintAssignable, Category = "Dialogue")
    FMythicOnDialogueEnded OnDialogueEnded;

    virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty> &OutLifetimeProps) const override;

protected:
    UPROPERTY(ReplicatedUsing = OnRep_ClientNode)
    FMythicDialogueClientNode ClientNode;

    UFUNCTION()
    void OnRep_ClientNode();


    UPROPERTY(Transient)
    TObjectPtr<UMythicDialogueGraph> ActiveGraph;

    FString ActiveNodeId;

    FMythicEntityId ActiveNpcId;

    TSet<FString> ConsumedRewardChoiceKeys;

private:
    enum class EReply : uint8 { Story, Chat, Act, Invite, Dismiss, Return };
    struct FReply {
        EReply Kind;
        int32 Index;
    };

    /** A world action that the speaker offers as a reply. */
    struct FAct {
        FMythicEntityId Subject;
        TWeakObjectPtr<const UMythicContextActionDefinition> Definition;
        uint32 Revision;
        FText Label;
        /** A service or help, such as paying a fine. The rest is how the player treats the speaker. */
        bool bBusiness;

        bool operator==(const FAct &Other) const { return Subject == Other.Subject && Definition == Other.Definition && Revision == Other.Revision; }
    };

    TArray<FReply> Replies;
    TArray<FAct> Acts;
    void BeginReplies(FText Line, const FMythicDialogueNode *Node = nullptr, const FText &Feedback = FText::GetEmpty());

    void AddReply(EReply Kind, const FText &Label, int32 Index = INDEX_NONE);
    void SendReplies();
    void ShowChat(AMythicPlayerState &Player, FText Line, const FText &Feedback = FText::GetEmpty());
    void AddActs(bool bBusiness);
    TArray<FAct> FindActs(const AMythicPlayerState &Player) const;
    void Answer(AMythicPlayerState &Player, FReply Reply);

    FGameplayTagContainer GatherOwnedTags(const FMythicEntityId &Speaker) const;

    void WriteClientNode(const FMythicDialogueNode &Node, const FGameplayTagContainer &Owned,
                         const FText &Feedback = FText::GetEmpty());

    void EndDialogueInternal();

    void NotifyClientNodeChanged();

    UMythicNarrativeImportSubsystem *ResolveImportSubsystem() const;

    bool bLastNotifiedActive = false;
    int32 NodeRevision = 0;
    TWeakObjectPtr<UMythicDialoguePanel> LocalPanel;
};
