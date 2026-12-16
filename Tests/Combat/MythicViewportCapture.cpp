#include "Tests/Combat/MythicViewportCapture.h"

#if WITH_DEV_AUTOMATION_TESTS && !UE_BUILD_SHIPPING && !UE_SERVER
#include "Mythic.h"
#include "Engine/GameEngine.h"
#include "Framework/Application/SlateApplication.h"
#include "HAL/FileManager.h"
#include "RHICommandList.h"
#include "RHIGPUReadback.h"
#include "Rendering/SlateRenderer.h"
#include "RenderingThread.h"
#include "Slate/SceneViewport.h"
#include "Slate/SlateViewportProvider.h"

struct FMythicViewportCapture::FRecording {
    struct FFrame {
        FRHIGPUTextureReadback Pixels{TEXT("MythicCaptureQA")};
        double At = 0.;
    };

    // Leave room for two frames in flight while the GPU fills the next one.
    FFrame Frames[3];
    int32 Head = 0;
    int32 Pending = 0;
    int32 Skipped = 0;
    FIntPoint Size;
    const SWindow* Target = nullptr;
    TUniquePtr<FArchive> Output;
    FDelegateHandle Callback;

    void Drain(FRHICommandListImmediate& Commands, bool bFinishing) {
        while (Pending) {
            auto& Frame = Frames[Head];
            if (!Frame.Pixels.IsReady()) {
                if (!bFinishing) break;
                Frame.Pixels.Wait(Commands, Frame.Pixels.GetLastCopyGPUMask());
            }
            int32 Pitch = 0;
            auto* Colors = static_cast<FColor*>(Frame.Pixels.Lock(Pitch));
            if (Colors) {
                *Output << Frame.At;
                const int32 Rows = Pitch == Size.X ? 1 : Size.Y;
                const int32 Bytes = Size.X * Size.Y * sizeof(FColor) / Rows;
                for (int32 Y = 0; Y < Rows; ++Y) Output->Serialize(Colors + Y * Pitch, Bytes);
                Frame.Pixels.Unlock();
            } else ++Skipped;
            Head = (Head + 1) % UE_ARRAY_COUNT(Frames);
            --Pending;
        }
    }

    void Capture(SWindow& Window, ISlateViewportProvider& Viewport) {
        if (&Window != Target) return;
        const double At = FPlatformTime::Seconds();
        FRHITexture* Texture = Viewport.GetBackBufferResource();
        if (!Texture || Texture->GetSizeXY() != Size || Texture->GetFormat() != PF_B8G8R8A8) {
            if (!Skipped) UE_LOG(Myth, Error, TEXT("MythicCaptureQA requires a fixed-size BGRA8 viewport"));
            ++Skipped;
            return;
        }
        auto& Commands = FRHICommandListImmediate::Get();
        Drain(Commands, false);
        if (Pending == UE_ARRAY_COUNT(Frames)) {
            ++Skipped;
            return;
        }
        auto& Frame = Frames[(Head + Pending) % UE_ARRAY_COUNT(Frames)];
        ++Pending;
        Frame.At = At;
        Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::Unknown, ERHIAccess::CopySrc));
        Frame.Pixels.EnqueueCopy(Commands, Texture);
        Commands.Transition(FRHITransitionInfo(Texture, ERHIAccess::CopySrc, ERHIAccess::Present));
    }
};

void FMythicViewportCapture::Record(const FString& StopFile) {
    if (Recording) return;
    auto* Engine = Cast<UGameEngine>(GEngine);
    if (!Engine || !Engine->SceneViewport || !Engine->GameViewportWindow.IsValid()) return;
    Recording = MakeShared<FRecording>();
    Recording->Output.Reset(IFileManager::Get().CreateFileWriter(*(StopFile + TEXT(".bgra")), FILEWRITE_NoReplaceExisting));
    if (!Recording->Output) {
        UE_LOG(Myth, Error, TEXT("MythicCaptureQA unable to create a new recording"));
        return;
    }
    const FIntPoint Size = Engine->SceneViewport->GetSizeXY();
    Recording->Size = Size;
    Recording->Target = Engine->GameViewportWindow.Pin().Get();
    Recording->Callback = FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().AddSP(
        Recording.ToSharedRef(), &FRecording::Capture);
    UE_LOG(Myth, Display, TEXT("MythicCaptureQA recording width=%d height=%d"), Size.X, Size.Y);
}

void FMythicViewportCapture::StopRecording() {
    if (!Recording || !Recording->Output) return;
    FSlateApplication::Get().GetRenderer()->OnBackBufferReadyToPresent().Remove(Recording->Callback);
    ENQUEUE_RENDER_COMMAND(FinishViewportRecording)([Session = Recording](FRHICommandListImmediate& Commands) {
        Session->Drain(Commands, true);
    });
    FlushRenderingCommands();
    UE_LOG(Myth, Display, TEXT("MythicCaptureQA recording skipped=%d"), Recording->Skipped);
    if (!Recording->Output->Close()) UE_LOG(Myth, Error, TEXT("MythicCaptureQA incomplete recording"));
    Recording.Reset();
}
#endif
