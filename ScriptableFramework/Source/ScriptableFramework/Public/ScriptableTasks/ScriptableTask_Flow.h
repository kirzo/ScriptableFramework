// Copyright 2026 kirzo

#pragma once

#include "CoreMinimal.h"
#include "ScriptableTasks/ScriptableTask.h"
#include "ScriptableTasks/ScriptableAction.h"
#include "ScriptableConditions/ScriptableRequirement.h"
#include "Engine/TimerHandle.h"
#include "ScriptableTask_Flow.generated.h"

/**
 * Latent task that waits for a specified amount of time before finishing.
 * Note: This task is primarily intended for 'Sequence' execution mode.
 * In 'Parallel' mode, all tasks start simultaneously, so this Wait will NOT block
 * other sibling tasks from executing (it will only delay the completion of the Action itself).
 */
UCLASS(DisplayName = "Wait", meta = (TaskCategory = "System|Flow"))
class SCRIPTABLEFRAMEWORK_API UScriptableTask_Wait : public UScriptableTask
{
	GENERATED_BODY()

public:
	/** The duration to wait in seconds. */
	UPROPERTY(EditAnywhere, Category = "Config", meta = (ClampMin = 0))
	float Duration = 1.0f;

	/** Random deviation added to the duration (Duration +/- RandomDeviation). */
	UPROPERTY(EditAnywhere, Category = "Config", meta = (ClampMin = 0, EditCondition = "Duration > 0"))
	float RandomDeviation = 0.0f;

protected:
	virtual void BeginTask() override;
	virtual void FinishTask() override;
	virtual void StopTask() override;

	UFUNCTION()
	void OnWaitFinished();

public:
#if WITH_EDITOR
	virtual FText GetDisplayTitle() const override;
#endif

private:
	FTimerHandle TimerHandle;
};

/**
 * Runs True Action or False Action depending on Requirement, evaluated when the task begins, and finishes
 * when that action does (at once if it is empty, which wins no race). Both actions and the requirement inherit the parent scope.
 */
UCLASS(DisplayName = "Branch", meta = (TaskCategory = "System|Flow"))
class SCRIPTABLEFRAMEWORK_API UScriptableTask_Branch : public UScriptableTask
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Branch", meta = (NoBinding))
	FScriptableRequirement Requirement;

	UPROPERTY(EditAnywhere, Category = "Branch", meta = (NoBinding))
	FScriptableAction TrueAction;

	UPROPERTY(EditAnywhere, Category = "Branch", meta = (NoBinding))
	FScriptableAction FalseAction;

	//~ UScriptableObject interface
	virtual void OnRegister() override;
	virtual void OnUnregister() override;
	//~ End of UScriptableObject interface

	virtual bool WinsRace() const override;

protected:
	//~ UScriptableTask interface
	virtual void ResetTask() override;
	virtual void BeginTask() override;
	virtual void FinishTask() override;
	virtual void StopTask() override;
	//~ End of UScriptableTask interface

#if WITH_EDITOR
	virtual FText GetDisplayTitle() const override;
#endif

	/** Runtime copy of the chosen action, kept after it finishes so Reset can revert its tasks. */
	UPROPERTY(Transient)
	FScriptableAction RuntimeAction;

private:
	void HandleActionFinished();
};