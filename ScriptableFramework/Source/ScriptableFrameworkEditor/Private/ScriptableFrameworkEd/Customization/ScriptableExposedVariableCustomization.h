// Copyright 2026 kirzo

#pragma once

#include "IDetailCustomization.h"
#include "Styling/SlateTypes.h"

class IBlueprintEditor;
class UBlueprint;

/** Adds "Expose to Scriptable" to the variables and components of an actor Blueprint: its tasks and conditions can then bind them under Exposed. */
class FScriptableExposedVariableCustomization : public IDetailCustomization
{
public:
	static TSharedPtr<IDetailCustomization> MakeInstance(TSharedPtr<IBlueprintEditor> InBlueprintEditor);

	virtual void CustomizeDetails(IDetailLayoutBuilder& DetailLayout) override;

private:
	explicit FScriptableExposedVariableCustomization(UBlueprint* InBlueprint) : Blueprint(InBlueprint) {}

	ECheckBoxState GetExposedState() const;
	void OnExposedChanged(ECheckBoxState NewState);

	TWeakObjectPtr<UBlueprint> Blueprint;
	FName VariableName;
};