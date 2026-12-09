// Copyright 2026 kirzo

#include "ScriptableExposedVariableCustomization.h"
#include "BlueprintEditorModule.h"
#include "DetailCategoryBuilder.h"
#include "DetailLayoutBuilder.h"
#include "DetailWidgetRow.h"
#include "Engine/Blueprint.h"
#include "Engine/SCS_Node.h"
#include "GameFramework/Actor.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "ScopedTransaction.h"
#include "UObject/PropertyWrapper.h"
#include "Widgets/Input/SCheckBox.h"
#include "Widgets/Text/STextBlock.h"

#define LOCTEXT_NAMESPACE "ScriptableExposedVariableCustomization"

namespace
{
	const FName ExposedKey(TEXT("ScriptableExposed"));
}

TSharedPtr<IDetailCustomization> FScriptableExposedVariableCustomization::MakeInstance(TSharedPtr<IBlueprintEditor> InBlueprintEditor)
{
	const TArray<UObject*>* Objects = InBlueprintEditor.IsValid() ? InBlueprintEditor->GetObjectsCurrentlyBeingEdited() : nullptr;
	UBlueprint* Blueprint = Objects && Objects->Num() == 1 ? Cast<UBlueprint>((*Objects)[0]) : nullptr;

	// Exposed properties are read from the actor holding the task, so only actor Blueprints offer it
	if (!Blueprint || !Blueprint->ParentClass || !Blueprint->ParentClass->IsChildOf<AActor>()) return nullptr;

	return MakeShareable(new FScriptableExposedVariableCustomization(Blueprint));
}

void FScriptableExposedVariableCustomization::CustomizeDetails(IDetailLayoutBuilder& DetailLayout)
{
	TArray<TWeakObjectPtr<UObject>> Objects;
	DetailLayout.GetObjectsBeingCustomized(Objects);

	const UPropertyWrapper* Wrapper = Objects.Num() == 1 ? Cast<UPropertyWrapper>(Objects[0].Get()) : nullptr;
	const FProperty* Property = Wrapper ? Wrapper->GetProperty() : nullptr;
	const UBlueprint* BlueprintObj = Blueprint.Get();
	if (!Property || !BlueprintObj) return;

	// Only what this Blueprint declares: inherited variables and components are marked where they are declared
	VariableName = Property->GetFName();
	if (FBlueprintEditorUtils::FindNewVariableIndex(BlueprintObj, VariableName) == INDEX_NONE && !FBlueprintEditorUtils::FindSCS_Node(BlueprintObj, VariableName)) return;

	const FText Label = LOCTEXT("ExposeToScriptable", "Expose to Scriptable");
	const FText Tooltip = LOCTEXT("ExposeToScriptableTooltip", "Should the tasks and conditions of this actor be able to bind this, under Exposed?");

	DetailLayout.EditCategory("Variable").AddCustomRow(Label)
	.NameContent()
	[
		SNew(STextBlock)
		.Text(Label)
		.ToolTipText(Tooltip)
		.Font(IDetailLayoutBuilder::GetDetailFont())
	]
	.ValueContent()
	[
		SNew(SCheckBox)
		.IsChecked(this, &FScriptableExposedVariableCustomization::GetExposedState)
		.OnCheckStateChanged(this, &FScriptableExposedVariableCustomization::OnExposedChanged)
		.ToolTipText(Tooltip)
	];
}

ECheckBoxState FScriptableExposedVariableCustomization::GetExposedState() const
{
	FString Value;
	const UBlueprint* BlueprintObj = Blueprint.Get();
	return BlueprintObj && FBlueprintEditorUtils::GetBlueprintVariableMetaData(BlueprintObj, VariableName, nullptr, ExposedKey, Value) ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
}

void FScriptableExposedVariableCustomization::OnExposedChanged(ECheckBoxState NewState)
{
	UBlueprint* BlueprintObj = Blueprint.Get();
	if (!BlueprintObj) return;

	const FScopedTransaction Transaction(LOCTEXT("SetExposeToScriptable", "Expose to Scriptable"));
	BlueprintObj->Modify();
	if (USCS_Node* Node = FBlueprintEditorUtils::FindSCS_Node(BlueprintObj, VariableName))
	{
		Node->Modify();
	}

	if (NewState == ECheckBoxState::Checked)
	{
		FBlueprintEditorUtils::SetBlueprintVariableMetaData(BlueprintObj, VariableName, nullptr, ExposedKey, TEXT("true"));
	}
	else
	{
		FBlueprintEditorUtils::RemoveBlueprintVariableMetaData(BlueprintObj, VariableName, nullptr, ExposedKey);
	}

	FBlueprintEditorUtils::MarkBlueprintAsModified(BlueprintObj);
}

#undef LOCTEXT_NAMESPACE