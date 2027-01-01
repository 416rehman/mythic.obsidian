// Copyright Stellar Games. All Rights Reserved.

#pragma once

#include "CoreMinimal.h"
#include "CommonUserWidget.h"
#include "MythicSectionHeader.generated.h"

class UCommonTextBlock;
class UImage;
class UTexture2D;

/** An emblem and heading with an optional count. The rows beneath it own input. */
UCLASS(Abstract)
class MYTHIC_API UMythicSectionHeader : public UCommonUserWidget {
    GENERATED_BODY()

public:
    /** Sets everything the header shows. An empty icon or trailing collapses rather than leaving a gap. */
    UFUNCTION(BlueprintCallable, Category = "Mythic|UI")
    void SetHeader(const FText &InLabel, const FText &InTrailing, UTexture2D *InIcon = nullptr);

    void SetEmblem(const FSlateBrush *Brush);

    UFUNCTION(BlueprintCallable, Category = "Mythic|UI")
    void SetLabel(const FText &InLabel) { LabelText = InLabel; Apply(); }

protected:
    virtual void NativePreConstruct() override;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UImage> Img_Emblem;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_Label;

    UPROPERTY(BlueprintReadOnly, meta = (BindWidgetOptional))
    TObjectPtr<UCommonTextBlock> Txt_Trailing;

    /** Previewed in the designer and used when a caller passes no icon. */
    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mythic|UI")
    FText LabelText;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mythic|UI")
    FText TrailingText;

    UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Mythic|UI")
    TObjectPtr<UTexture2D> IconTexture;

private:
    void Apply();
    void ApplyEmblem();

    bool bHasCustomEmblem = false;
};
