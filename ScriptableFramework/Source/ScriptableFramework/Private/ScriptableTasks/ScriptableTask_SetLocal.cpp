// Copyright 2026 kirzo

#include "ScriptableTasks/ScriptableTask_SetLocal.h"
#include "ScriptableContainer.h"
#include "ScriptableNodes/ScriptableGraph.h"
#include "ScriptablePropertyUtilities.h"
#include "Core/KzNamedVariant.h"
#include "StructUtils/PropertyBag.h"
#include "UObject/UnrealType.h"

UScriptableTask_SetLocal::UScriptableTask_SetLocal()
{
	bStoppable = false;
}

void UScriptableTask_SetLocal::BeginTask()
{
	if (!VarName.IsNone())
	{
		// Straight into the declared local: adding it to the bag again would retype it for its readers.
		FInstancedPropertyBag* Locals = GetMutableLocals();
		const FPropertyBagPropertyDesc* Desc = Locals ? Locals->FindPropertyDescByName(VarName) : nullptr;
		const FProperty* Property = Desc ? Desc->CachedProperty : nullptr;
		if (!Property || !Value.ToProperty(Property, Property->ContainerPtrToValuePtr<void>(Locals->GetMutableValue().GetMemory())))
		{
			UE_LOG(LogScriptableTask, Warning, TEXT("%s: Local '%s' not found or of another type; nothing written."), *GetName(), *VarName.ToString());
		}
	}
	Finish();
}

#if WITH_EDITOR
FText UScriptableTask_SetLocal::GetDisplayTitle() const
{
	if (VarName.IsNone()) return INVTEXT("Set Local");
	return FText::Format(INVTEXT("Set Local: {0}"), FText::FromName(VarName));
}

void UScriptableTask_SetLocal::PostEditChangeProperty(FPropertyChangedEvent& PropertyChangedEvent)
{
	Super::PostEditChangeProperty(PropertyChangedEvent);

	if (PropertyChangedEvent.GetPropertyName() != GET_MEMBER_NAME_CHECKED(UScriptableTask_SetLocal, VarName))
	{
		SyncValueType();
		return;
	}

	// The copies of a template already took the name, but only the template hears of it.
	TArray<UObject*> Tasks;
	GetArchetypeInstances(Tasks);
	Tasks.Add(this);
	for (UObject* Object : Tasks)
	{
		UScriptableTask_SetLocal* Task = CastChecked<UScriptableTask_SetLocal>(Object);
		if (Task->FindOwningLocal())
		{
			Task->SyncValueType();
		}
		else if (Task->Value.IsValid())
		{
			Task->Modify(false);
			Task->Value.Reset();
		}
	}
}

void UScriptableTask_SetLocal::SyncValueType()
{
	const FKzNamedVariant* Local = FindOwningLocal();
	if (Local && (Value.GetType() != Local->GetValue().GetType() || Value.GetTypeObject() != Local->GetValue().GetTypeObject()))
	{
		Modify(false);
		Value.SetType(Local->GetValue().GetType(), Local->GetValue().GetTypeObject());
	}
}

TArray<FString> UScriptableTask_SetLocal::GetLocalNames() const
{
	TArray<FString> Names;
	const TConstArrayView<FKzNamedVariant> Locals = FScriptablePropertyUtilities::FindLocalsDeclarationFor(this);
	Names.Reserve(Locals.Num());
	for (const FKzNamedVariant& Var : Locals)
	{
		if (!Var.GetName().IsNone()) Names.Add(Var.GetName().ToString());
	}
	return Names;
}

const FKzNamedVariant* UScriptableTask_SetLocal::FindOwningLocal() const
{
	if (VarName.IsNone()) return nullptr;

	const TConstArrayView<FKzNamedVariant> Locals = FScriptablePropertyUtilities::FindLocalsDeclarationFor(this);
	for (const FKzNamedVariant& Var : Locals)
	{
		if (Var.GetName() == VarName) return &Var;
	}
	return nullptr;
}
#endif