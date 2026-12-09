// Copyright 2026 kirzo

#include "ScriptableTasks/ScriptableTask_NestedAction.h"

void UScriptableTask_NestedAction::OnRegister()
{
	Super::OnRegister();

	if (!RuntimeAction.IsRunning())
	{
		InstantiateRuntimeAction();
	}
}

void UScriptableTask_NestedAction::OnUnregister()
{
	Super::OnUnregister();

	TeardownRuntimeAction();
}

void UScriptableTask_NestedAction::ResetTask()
{
	if (RuntimeAction.IsRunning())
	{
		RuntimeAction.Finish();
	}

	InstantiateRuntimeAction();
}

void UScriptableTask_NestedAction::BeginTask()
{
	if (RuntimeAction.Tasks.IsEmpty())
	{
		Finish();
		return;
	}

	RuntimeAction.Begin();
}

void UScriptableTask_NestedAction::FinishTask()
{
	// Symmetric with RunAsset: ensure the inner action is fully torn down before we propagate.
	RuntimeAction.OnActionFinish.RemoveAll(this);

	if (RuntimeAction.IsRunning())
	{
		RuntimeAction.Finish();
	}
	RuntimeAction.Unregister();
}

void UScriptableTask_NestedAction::StopTask()
{
	// Force-finish propagates Stop down to every inner task. Unbind first so the cascade doesn't try
	// to re-enter Finish on this already-stopped outer task.
	RuntimeAction.OnActionFinish.RemoveAll(this);

	if (RuntimeAction.IsRunning())
	{
		RuntimeAction.Finish(/*bForce=*/true);
	}
}

void UScriptableTask_NestedAction::InstantiateRuntimeAction()
{
	TeardownRuntimeAction();

	RuntimeAction.InitNested(Action, *this);
	RuntimeAction.OnActionFinish.AddUObject(this, &UScriptableTask_NestedAction::HandleActionFinished);
}

void UScriptableTask_NestedAction::TeardownRuntimeAction()
{
	RuntimeAction.OnActionFinish.RemoveAll(this);
	RuntimeAction.ReleaseNested();
}

void UScriptableTask_NestedAction::HandleActionFinished()
{
	// Defer to the standard task lifecycle. If we're in a loop, FinishWithOutput will call BeginTask
	// again which re-enters RuntimeAction.Begin on the cloned tasks (their Status is reset by Begin).
	Finish();
}

#if WITH_EDITOR
FText UScriptableTask_NestedAction::GetDisplayTitle() const
{
	if (!ActionName.IsEmpty())
	{
		return FText::FromString(ActionName);
	}
	return INVTEXT("Nested Action");
}
#endif
