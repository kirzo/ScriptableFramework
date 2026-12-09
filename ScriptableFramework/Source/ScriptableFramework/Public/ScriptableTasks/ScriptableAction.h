// Copyright 2026 kirzo

#pragma once

#include "CoreMinimal.h"
#include "ScriptableContainer.h"
#include "ScriptableAction.generated.h"

class UScriptableObject;
class UScriptableTask;
class UScriptableActionRunner;
struct FScriptableContext;

DECLARE_MULTICAST_DELEGATE(FScriptableActionNativeDelegate);

/** Defines how the tasks within the action container are executed. */
UENUM(BlueprintType)
enum class EScriptableActionMode : uint8
{
	/** Tasks are executed one by one in order. Fails if any task fails. */
	Sequence,

	/** All tasks start at the same time. Finishes when all finish. */
	Parallel,

	/** All tasks start at the same time. Finishes when the first one finishes, stopping the rest: a task that holds something while another runs. */
	Race,
};

/**
 * A container struct that holds a list of tasks, defines their execution flow,
 * and acts as the "Root" execution context (holding shared data and bindings).
 */
USTRUCT(BlueprintType)
struct SCRIPTABLEFRAMEWORK_API FScriptableAction : public FScriptableContainer
{
	GENERATED_BODY()

	friend class UScriptableTask_RunAsset;
	friend class UScriptableTask_NestedAction;
	friend class UScriptableTask_Branch;
	friend class UScriptableActionRunner;

public:
	FScriptableAction();
	~FScriptableAction();

	// -------------------------------------------------------------------
	// Configuration
	// -------------------------------------------------------------------
public:
	/** Execution mode for the tasks (e.g., Sequence vs Parallel). */
	UPROPERTY(EditAnywhere, Category = "Config")
	EScriptableActionMode Mode = EScriptableActionMode::Parallel;

	/** The list of tasks to execute. */
	UPROPERTY(EditAnywhere, Instanced, Category = "Tasks")
	TArray<TObjectPtr<UScriptableTask>> Tasks;

	FScriptableActionNativeDelegate OnActionBegin;
	FScriptableActionNativeDelegate OnActionFinish;

private:
	/** The index of the currently running task (used in Sequence mode). */
	UPROPERTY(Transient)
	int32 CurrentTaskIndex = 0;

	/** True if the action is currently running. */
	UPROPERTY(Transient)
	bool bIsRunning = false;

	// -------------------------------------------------------------------
	// API
	// -------------------------------------------------------------------
public:
	/**
	 * Creates a deep copy of this action and all its sub-tasks.
	 * @param NewOuter The object that will own the newly instanced tasks (usually the component running the action).
	 * @return A fresh, un-registered copy of the action.
	 */
	FScriptableAction Clone(UObject* NewOuter) const;

	/**
	 * Starts the execution of the action.
	 * Registers tasks under the hood and begins the flow.
	 * @param Owner The object responsible for running this action (e.g., a Component).
	 */
	void Run(UObject* Owner);

	/**
	 * Takes ownership of the action: the caller's value is moved into a runtime UScriptableActionRunner
	 * that keeps it (and its tasks) alive until OnActionFinish. Returns the runner so callers can cancel
	 * or query state; ignore the return for fire-and-forget.
	 */
	static UScriptableActionRunner* Run(FScriptableAction&& Action, UObject* Owner);

	/** Executes the action using values from an external context. The external context's values replace the internal bag values for this execution. */
	void Run(UObject* Owner, const FScriptableContext& Context);

	/** As above, with external context applied before launch. */
	static UScriptableActionRunner* Run(FScriptableAction&& Action, UObject* Owner, const FScriptableContext& Context);

	/** Executes a copy of the provided action. */
	static UScriptableActionRunner* RunCopy(UObject* Owner, const FScriptableAction& SourceAction);

	/** As above, with external context applied before launch. */
	static UScriptableActionRunner* RunCopy(UObject* Owner, const FScriptableAction& SourceAction, const FScriptableContext& Context);

	/**
	 * If InstanceAction is a member of Owner via an EditDefaultsOnly (CPF_DisableEditOnInstance)
	 * UPROPERTY, returns the same property on Owner's class CDO so callers see authoritative state
	 * unaffected by stale per-instance overrides. Otherwise returns InstanceAction as-is. Null-safe.
	 */
	static const FScriptableAction* ResolveAuthoritative(const FScriptableAction* InstanceAction, const UObject* Owner);

	/**
	 * Reverts the action's effects and cleans up memory.
	 * Stops it first if it is running, then calls Reset on all tasks and unregisters them safely.
	 */
	void Reset();

	/** Returns true if the action is currently executing. */
	bool IsRunning() const { return bIsRunning; }

private:
	/**
	 * Initializes the action and registers sub-tasks with the owner.
	 * Populates the BindingSourceMap with the children tasks.
	 */
	void Register(UObject* InOwner);

	/** Cleans up tasks, unregisters them, and clears the Binding Map. */
	void Unregister();

	/** Starts the execution of the action. */
	void Begin();

	/** Finish the execution immediately. */
	void Finish(bool bForce = false);

	void BeginSubTask(UScriptableTask* Task);
	void OnSubTaskFinished(UScriptableTask* Task);

	/**
	 * Makes this a runtime copy of Source that runs inside Host: Source's tasks cloned under Host, Host's context
	 * and, unless Source declares its own, Host's locals. Registers it with Host's owner.
	 */
	void InitNested(const FScriptableAction& Source, UScriptableTask& Host);

	/** Finishes a copy made by InitNested, unregisters it and drops its tasks. */
	void ReleaseNested();
};