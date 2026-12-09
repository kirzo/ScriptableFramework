// Copyright 2026 kirzo

#include "ScriptableActionCustomization.h"
#include "ScriptableTasks/ScriptableTask.h"
#include "ScriptableTasks/ScriptableAction.h"
#include "ScriptableTasks/ScriptableActionAsset.h"
#include "ScriptableFrameworkEditorStyle.h"

#define LOCTEXT_NAMESPACE "FScriptableActionCustomization"

UClass* FScriptableActionCustomization::GetBaseClass() const
{
	return UScriptableTask::StaticClass();
}

FName FScriptableActionCustomization::GetListPropertyName() const
{
	return GET_MEMBER_NAME_CHECKED(FScriptableAction, Tasks);
}

FName FScriptableActionCustomization::GetModePropertyName() const
{
	return GET_MEMBER_NAME_CHECKED(FScriptableAction, Mode);
}

FSlateColor FScriptableActionCustomization::GetIconColor() const
{
	return FScriptableFrameworkEditorStyle::TaskColor;
}

FText FScriptableActionCustomization::GetAddButtonTooltip() const
{
	return LOCTEXT("AddTaskTooltip", "Add new Task.");
}

FText FScriptableActionCustomization::GetRemoveButtonTooltip() const
{
	return LOCTEXT("RemoveTasksTooltip", "Remove all Tasks.");
}

UClass* FScriptableActionCustomization::GetWrapperClass() const
{
	return UScriptableTask_RunAsset::StaticClass();
}

FText FScriptableActionCustomization::GetModeText() const
{
	uint8 Value;
	if (ModeHandle.IsValid() && ModeHandle->GetValue(Value) == FPropertyAccess::Success)
	{
		const EScriptableActionMode Mode = (EScriptableActionMode)Value;
		switch (Mode)
		{
			case EScriptableActionMode::Sequence: return LOCTEXT("ModeSequence", "Sequence");
			case EScriptableActionMode::Parallel: return LOCTEXT("ModeParallel", "Parallel");
			case EScriptableActionMode::Race: return LOCTEXT("ModeRace", "Race");
		}
	}
	return FText::GetEmpty();
}

FSlateColor FScriptableActionCustomization::GetModeColor() const
{
	uint8 Value;
	if (ModeHandle.IsValid() && ModeHandle->GetValue(Value) == FPropertyAccess::Success)
	{
		const EScriptableActionMode Mode = (EScriptableActionMode)Value;
		switch (Mode)
		{
			case EScriptableActionMode::Sequence: return FLinearColor(0.02f, 0.4f, 0.1f);
			case EScriptableActionMode::Parallel: return FLinearColor(0.1f, 0.2f, 0.4f);
			case EScriptableActionMode::Race: return FLinearColor(0.3f, 0.1f, 0.5f);
		}
	}
	return FSlateColor::UseForeground();
}

FText FScriptableActionCustomization::GetModeTooltip() const
{
	return LOCTEXT("ToggleModeTooltip", "Switch between Sequence, Parallel and Race (finishes with the first task to finish) execution.");
}

#undef LOCTEXT_NAMESPACE