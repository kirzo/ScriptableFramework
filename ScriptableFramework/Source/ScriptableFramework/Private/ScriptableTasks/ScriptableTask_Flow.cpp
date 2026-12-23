// Copyright 2026 kirzo

#include "ScriptableTasks/ScriptableTask_Flow.h"
#include "Engine/World.h"
#include "TimerManager.h"

void UScriptableTask_Wait::BeginTask()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		// Fallback: If no world (e.g. asset editor preview), finish immediately to avoid getting stuck.
		Finish();
		return;
	}

	float FinalDuration = Duration;

	if (FinalDuration > UE_KINDA_SMALL_NUMBER && RandomDeviation > UE_KINDA_SMALL_NUMBER)
	{
		FinalDuration += FMath::RandRange(-RandomDeviation, RandomDeviation);
	}

	// Clamp to ensure we don't wait for negative time
	FinalDuration = FMath::Max(0.0f, FinalDuration);

	if (FinalDuration <= UE_KINDA_SMALL_NUMBER)
	{
		World->GetTimerManager().SetTimerForNextTick(this, &UScriptableTask_Wait::OnWaitFinished);
	}
	else
	{
		World->GetTimerManager().SetTimer(TimerHandle, this, &UScriptableTask_Wait::OnWaitFinished, FinalDuration, false);
	}
}

void UScriptableTask_Wait::OnWaitFinished()
{
	Finish();
}

void UScriptableTask_Wait::FinishTask()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(TimerHandle);
	}
}

void UScriptableTask_Wait::StopTask()
{
	if (UWorld* World = GetWorld())
	{
		World->GetTimerManager().ClearTimer(TimerHandle);
	}
}

#if WITH_EDITOR
FText UScriptableTask_Wait::GetDisplayTitle() const
{
	FNumberFormattingOptions NumberOptions;
	NumberOptions.MaximumFractionalDigits = 2;

	FText DurationText;
	FString BindingName;
	if (GetBindingDisplayText(GET_MEMBER_NAME_CHECKED(UScriptableTask_Wait, Duration), BindingName))
	{
		DurationText = FText::Format(INVTEXT("\"{0}\""), FText::FromString(BindingName));
	}
	else
	{
		DurationText = FText::AsNumber(Duration, &NumberOptions);
	}

	if (BindingName.IsEmpty() && Duration <= UE_KINDA_SMALL_NUMBER)
	{
		return FText::Format(INVTEXT("Wait until next tick"), DurationText, FText::AsNumber(RandomDeviation));
	}

	if (RandomDeviation > 0.0)
	{
		return FText::Format(INVTEXT("Wait {0}s (+/- {1})"), DurationText, FText::AsNumber(RandomDeviation));
	}

	return FText::Format(INVTEXT("Wait {0} s"), DurationText);
}
#endif

// ------------------------------------------------------------------------------------------------
// Branch
// ------------------------------------------------------------------------------------------------

void UScriptableTask_Branch::OnRegister()
{
	Super::OnRegister();

	// Same scope hand-off as Nested Requirement
	Requirement.SetInheritedContext(GetContext());
	if (Requirement.LocalsDefinitions.Num() == 0)
	{
		Requirement.SetInheritedLocals(GetMutableLocals());
	}
	Requirement.Register(GetOwner());
}

void UScriptableTask_Branch::OnUnregister()
{
	Super::OnUnregister();

	Requirement.Unregister();
	RuntimeAction.OnActionFinish.RemoveAll(this);
	RuntimeAction.ReleaseNested();
}

bool UScriptableTask_Branch::WinsRace() const
{
	return Super::WinsRace() && RuntimeAction.Tasks.ContainsByPredicate([](const UScriptableTask* Task) { return Task && Task->WinsRace(); });
}

void UScriptableTask_Branch::ResetTask()
{
	RuntimeAction.OnActionFinish.RemoveAll(this);
	RuntimeAction.Reset();
	RuntimeAction.Tasks.Empty();
}

void UScriptableTask_Branch::BeginTask()
{
	RuntimeAction.OnActionFinish.RemoveAll(this);
	RuntimeAction.ReleaseNested();
	RuntimeAction.InitNested(Requirement.Evaluate() ? TrueAction : FalseAction, *this);

	if (RuntimeAction.Tasks.IsEmpty())
	{
		Finish();
		return;
	}

	RuntimeAction.OnActionFinish.AddUObject(this, &UScriptableTask_Branch::HandleActionFinished);
	RuntimeAction.Begin();
}

void UScriptableTask_Branch::FinishTask()
{
	RuntimeAction.OnActionFinish.RemoveAll(this);
	if (RuntimeAction.IsRunning())
	{
		RuntimeAction.Finish();
	}
}

void UScriptableTask_Branch::StopTask()
{
	RuntimeAction.OnActionFinish.RemoveAll(this);
	if (RuntimeAction.IsRunning())
	{
		RuntimeAction.Finish(/*bForce=*/true);
	}
}

void UScriptableTask_Branch::HandleActionFinished()
{
	Finish();
}

#if WITH_EDITOR
FText UScriptableTask_Branch::GetDisplayTitle() const
{
	return INVTEXT("Branch");
}
#endif

#undef LOCTEXT_NAMESPACE