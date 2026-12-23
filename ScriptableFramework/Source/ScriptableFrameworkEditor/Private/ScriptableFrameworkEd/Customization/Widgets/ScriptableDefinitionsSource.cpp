// Copyright 2026 kirzo

#include "ScriptableFrameworkEd/Customization/Widgets/ScriptableDefinitionsSource.h"
#include "ScriptableContainer.h"
#include "ScriptableObject.h"
#include "ScriptableRuntimeData.h"
#include "ScriptableNodes/ScriptableGraph.h"
#include "ScriptableNodes/ScriptableNode_Exit.h"
#include "ScriptableNodes/ScriptableNode_Finish.h"
#include "ScriptableNodes/ScriptableNode_Task.h"
#include "ScriptableFrameworkEd/Graph/ScriptableEdGraphNode.h"
#include "ScriptableTasks/ScriptableTask_CallFunction.h"
#include "ScriptableTasks/ScriptableTask_SetLocal.h"
#include "Bindings/ScriptablePropertyBindings.h"

#include "Algo/Reverse.h"
#include "EdGraph/EdGraph.h"
#include "Engine/World.h"
#include "Misc/PackageName.h"
#include "PropertyBindingDataView.h"
#include "PropertyHandle.h"

#define LOCTEXT_NAMESPACE "ScriptableDefinitionsSource"

namespace ScriptableDefinitionsSource
{
	/** The fields of a task that name a Local directly rather than binding to it. */
	void GetLocalNameFields(UScriptableObject& Object, TArray<FName*>& OutFields)
	{
		if (UScriptableTask_SetLocal* SetLocal = Cast<UScriptableTask_SetLocal>(&Object))
		{
			OutFields.Add(&SetLocal->VarName);
		}
		if (UScriptableTask_CallFunction* CallFunction = Cast<UScriptableTask_CallFunction>(&Object))
		{
			OutFields.Add(&CallFunction->ResultLocal);
		}
	}

	const FProperty* GetEntriesProperty(EScriptableDefinitionsTab Tab)
	{
		return FScriptableContainer::StaticStruct()->FindPropertyByName(Tab == EScriptableDefinitionsTab::Locals
			? GET_MEMBER_NAME_CHECKED(FScriptableContainer, LocalsDefinitions)
			: GET_MEMBER_NAME_CHECKED(FScriptableContainer, ContextDefinitions));
	}

	bool ReadsName(const FScriptablePropertyBinding& Binding, const FGuid& SourceID, FName Name)
	{
		const TConstArrayView<FPropertyBindingPathSegment> Segments = Binding.SourcePath.GetSegments();
		return Binding.SourceID == SourceID && Segments.Num() > 0 && Segments[0].GetName() == Name;
	}

	/** Whether the wire leaves the graph's Exit node from the output's pin. */
	bool IsOutputWire(const UScriptableGraph& Graph, const FScriptableGraphConnection& Wire, FName Output)
	{
		return Wire.From.PinName == Output && Graph.Nodes.ContainsByPredicate([&Wire](const TObjectPtr<UScriptableNode>& Node)
		{
			return Node && Node->IsA<UScriptableNode_Exit>() && Node->GetBindingID() == Wire.From.NodeID;
		});
	}
}

const FGuid& FScriptableDefinitionsSource::GetSourceID(ETab Tab)
{
	return Tab == ETab::Locals ? ScriptableBindingSources::LocalsStructID : ScriptableBindingSources::ContextStructID;
}

void FScriptableDefinitionsSource::RedirectReferences(ETab Tab, FName OldName, FName NewName)
{
	if (Tab == ETab::Outputs)
	{
		return;
	}

	const FGuid& SourceID = GetSourceID(Tab);
	auto Redirect = [&](UScriptableObject& Object)
	{
		TArray<FName*> LocalNameFields;
		if (Tab == ETab::Locals)
		{
			ScriptableDefinitionsSource::GetLocalNameFields(Object, LocalNameFields);
		}

		const bool bReadsOldName = Object.GetPropertyBindings().Bindings.ContainsByPredicate([&](const FScriptablePropertyBinding& Binding) { return ScriptableDefinitionsSource::ReadsName(Binding, SourceID, OldName); })
			|| LocalNameFields.ContainsByPredicate([OldName](const FName* Field) { return *Field == OldName; });
		if (!bReadsOldName)
		{
			return;
		}

		// Snapshot before the change, so undo restores the old name. The owner is what gets saved.
		Object.Modify(false);
		for (FScriptablePropertyBinding& Binding : Object.GetPropertyBindings().Bindings)
		{
			if (ScriptableDefinitionsSource::ReadsName(Binding, SourceID, OldName))
			{
				Binding.SourcePath.GetMutableSegments()[0].SetName(NewName);
			}
		}
		for (FName* Field : LocalNameFields)
		{
			if (*Field == OldName)
			{
				*Field = NewName;
			}
		}
	};
	ForEachObjectInScope(Tab, Redirect);
	ForEachObjectInFollowers(Tab, Redirect);
}

void FScriptableDefinitionsSource::SyncLocalTypes() const
{
	auto Sync = [](UScriptableObject& Object)
	{
		if (UScriptableTask_SetLocal* SetLocal = Cast<UScriptableTask_SetLocal>(&Object))
		{
			SetLocal->SyncValueType();
		}
	};
	ForEachObjectInScope(ETab::Locals, Sync);
	ForEachObjectInFollowers(ETab::Locals, Sync);
}

int32 FScriptableDefinitionsSource::CountReferences(ETab Tab, FName Name) const
{
	if (Tab == ETab::Outputs)
	{
		return 0;
	}

	const FGuid& SourceID = GetSourceID(Tab);
	int32 Count = 0;
	ForEachObjectInScope(Tab, [&](UScriptableObject& Object)
	{
		for (const FScriptablePropertyBinding& Binding : Object.GetPropertyBindings().Bindings)
		{
			Count += ScriptableDefinitionsSource::ReadsName(Binding, SourceID, Name) ? 1 : 0;
		}

		if (Tab == ETab::Locals)
		{
			TArray<FName*> LocalNameFields;
			ScriptableDefinitionsSource::GetLocalNameFields(Object, LocalNameFields);
			for (const FName* Field : LocalNameFields)
			{
				Count += *Field == Name ? 1 : 0;
			}
		}
	});
	return Count;
}

void FScriptableDefinitionsSource::VisitObject(UScriptableObject& Object, ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit)
{
	Visit(Object);

	// Nested containers (NestedAction's Action, NestedRequirement's Requirement) share the scope, except one
	// declaring its own Locals, whose bindings resolve to its own bag.
	for (TFieldIterator<FStructProperty> It(Object.GetClass()); It; ++It)
	{
		FStructProperty* StructProp = *It;
		if (!StructProp->Struct->IsChildOf(FScriptableContainer::StaticStruct()))
		{
			continue;
		}

		FScriptableContainer* Nested = StructProp->ContainerPtrToValuePtr<FScriptableContainer>(&Object);
		if (Nested && !(Tab == ETab::Locals && Nested->LocalsDefinitions.Num() > 0))
		{
			VisitContainer(*Nested, StructProp->Struct, Tab, Visit);
		}
	}
}

void FScriptableDefinitionsSource::VisitContainer(FScriptableContainer& Container, const UScriptStruct* Struct, ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit)
{
	for (TFieldIterator<FArrayProperty> It(Struct); It; ++It)
	{
		FArrayProperty* ArrayProp = *It;
		FObjectProperty* InnerObjProp = CastField<FObjectProperty>(ArrayProp->Inner);
		if (!InnerObjProp || !InnerObjProp->PropertyClass->IsChildOf(UScriptableObject::StaticClass()))
		{
			continue;
		}

		FScriptArrayHelper Helper(ArrayProp, ArrayProp->ContainerPtrToValuePtr<void>(&Container));
		for (int32 Index = 0; Index < Helper.Num(); ++Index)
		{
			if (UScriptableObject* Object = Cast<UScriptableObject>(InnerObjProp->GetObjectPropertyValue(Helper.GetRawPtr(Index))))
			{
				VisitObject(*Object, Tab, Visit);
			}
		}
	}
}

FScriptableContainerDefinitionsSource::FScriptableContainerDefinitionsSource(const TSharedRef<IPropertyHandle>& InHandle)
	: Handle(InHandle)
{
	TArray<UObject*> OuterObjects;
	InHandle->GetOuterObjects(OuterObjects);
	for (UObject* Outer : OuterObjects)
	{
		Owners.Add(Outer);
	}

	TArray<void*> RawData;
	InHandle->AccessRawData(RawData);
	Container = RawData.Num() == 1 ? static_cast<FScriptableContainer*>(RawData[0]) : nullptr;
	const FStructProperty* StructProperty = CastField<FStructProperty>(InHandle->GetProperty());
	ContainerStruct = StructProperty ? StructProperty->Struct.Get() : FScriptableContainer::StaticStruct();

	// Up to the owner, whose handle has no property. An array and its element are two handles with one name.
	TSharedPtr<IPropertyHandle> Step = InHandle;
	while (Step.IsValid() && Step->GetProperty())
	{
		const int32 Index = Step->GetIndexInArray();
		Path.AddPathSegment(Step->GetProperty()->GetFName(), Index);
		Step = Step->GetParentHandle();
		if (Index != INDEX_NONE && Step.IsValid())
		{
			Step = Step->GetParentHandle();
		}
	}
	Algo::Reverse(Path.GetMutableSegments());
}

FScriptableContainer* FScriptableContainerDefinitionsSource::GetContainer() const
{
	for (const TWeakObjectPtr<UObject>& Owner : Owners)
	{
		if (!Owner.IsValid())
		{
			return nullptr;
		}
	}
	return Owners.IsEmpty() ? nullptr : Container;
}

FScriptableContainer* FScriptableContainerDefinitionsSource::FindContainerIn(UObject& Copy) const
{
	TArray<FPropertyBindingPathIndirection> Steps;
	const bool bFound = Path.ResolveIndirectionsWithValue(FPropertyBindingDataView(&Copy), Steps) && !Steps.IsEmpty();
	return bFound ? static_cast<FScriptableContainer*>(Steps.Last().GetMutablePropertyAddress()) : nullptr;
}

void FScriptableContainerDefinitionsSource::ForEachFollower(TFunctionRef<void(UObject&, FScriptableContainer&)> Visit) const
{
	for (const TWeakObjectPtr<UObject>& Follower : Followers)
	{
		UObject* Copy = Follower.Get();
		if (FScriptableContainer* Other = Copy ? FindContainerIn(*Copy) : nullptr)
		{
			Visit(*Copy, *Other);
		}
	}
}

bool FScriptableContainerDefinitionsSource::IsValid() const
{
	return GetContainer() != nullptr;
}

FText FScriptableContainerDefinitionsSource::GetTitle() const
{
	const UPackage* Package = GetPackage();
	const FText AssetName = Package ? FText::FromString(FPackageName::GetShortName(Package->GetName())) : FText::GetEmpty();
	return FText::Format(LOCTEXT("ContainerTitle", "{0} {1}: Context & Locals"), AssetName, Handle->GetPropertyDisplayName());
}

UPackage* FScriptableContainerDefinitionsSource::GetPackage() const
{
	const UObject* Owner = Owners.IsEmpty() ? nullptr : Owners[0].Get();
	return Owner ? Owner->GetPackage() : nullptr;
}

TArray<FKzParamDef> FScriptableContainerDefinitionsSource::GetContext() const
{
	const FScriptableContainer* Current = GetContainer();
	return Current ? Current->ContextDefinitions.Array() : TArray<FKzParamDef>();
}

void FScriptableContainerDefinitionsSource::SetContext(const TArray<FKzParamDef>& Entries)
{
	// The set iterates in insertion order once rebuilt.
	if (FScriptableContainer* Current = GetContainer())
	{
		Current->ContextDefinitions.Empty(Entries.Num());
		Current->ContextDefinitions.Append(Entries);
	}
}

TArray<FKzNamedVariant>* FScriptableContainerDefinitionsSource::GetLocals() const
{
	FScriptableContainer* Current = GetContainer();
	return Current ? &Current->LocalsDefinitions : nullptr;
}

void FScriptableContainerDefinitionsSource::BeginChange(ETab Tab)
{
	Followers.Reset();
	if (const FScriptableContainer* Current = GetContainer())
	{
		TArray<UObject*> Copies;
		Owners[0]->GetArchetypeInstances(Copies);
		for (UObject* Copy : Copies)
		{
			// Rebuilding the bags of a running action would lose its values.
			const UWorld* World = Copy->GetWorld();
			const FScriptableContainer* Other = World && World->IsGameWorld() ? nullptr : FindContainerIn(*Copy);
			if (Other && ScriptableDefinitionsSource::GetEntriesProperty(Tab)->Identical_InContainer(Current, Other))
			{
				Copy->Modify(false);
				Followers.Add(Copy);
			}
		}
	}

	if (Handle->IsValidHandle())
	{
		Handle->NotifyPreChange();
		return;
	}

	// The details panel the window came from rebuilt: the owners themselves are snapshot.
	for (const TWeakObjectPtr<UObject>& Owner : Owners)
	{
		if (UObject* Object = Owner.Get())
		{
			Object->Modify();
		}
	}
}

void FScriptableContainerDefinitionsSource::EndChange(ETab Tab)
{
	FScriptableContainer* Current = GetContainer();
	if (!Current)
	{
		return;
	}

	Current->ConstructContext();
	Current->ConstructLocals();

	// Before the owners hear of the change: copies are rebuilt then, keeping as their own whatever differs from the owner.
	ForEachFollower([Current, Tab](UObject&, FScriptableContainer& Other)
	{
		ScriptableDefinitionsSource::GetEntriesProperty(Tab)->CopyCompleteValue_InContainer(&Other, Current);
		Other.ConstructContext();
		Other.ConstructLocals();
	});
	if (Tab == ETab::Locals)
	{
		SyncLocalTypes();
	}
	else
	{
		// The tasks nested in the owners don't hear of it, and their auto-bindings read the Context.
		for (const TWeakObjectPtr<UObject>& Owner : Owners)
		{
			UScriptableObject::BakeAutoBindingsIn(*Owner);
		}
		ForEachFollower([](UObject& Copy, FScriptableContainer&)
		{
			// Following its template leaves nothing to save.
			UPackage* Package = Copy.GetPackage();
			const bool bWasDirty = Package->IsDirty();
			UScriptableObject::BakeAutoBindingsIn(Copy);
			Package->SetDirtyFlag(bWasDirty);
		});
	}
	Followers.Reset();

	if (Handle->IsValidHandle())
	{
		Handle->NotifyPostChange(EPropertyChangeType::ValueSet);
	}
	else
	{
		for (const TWeakObjectPtr<UObject>& Owner : Owners)
		{
			if (UObject* Object = Owner.Get())
			{
				Object->PostEditChange();
			}
		}
	}
}

void FScriptableContainerDefinitionsSource::ForEachObjectInScope(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const
{
	if (FScriptableContainer* Current = GetContainer())
	{
		VisitContainer(*Current, ContainerStruct, Tab, Visit);
	}
}

void FScriptableContainerDefinitionsSource::ForEachObjectInFollowers(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const
{
	ForEachFollower([this, Tab, &Visit](UObject&, FScriptableContainer& Other)
	{
		VisitContainer(Other, ContainerStruct, Tab, Visit);
	});
}

FScriptableGraphDefinitionsSource::FScriptableGraphDefinitionsSource(UScriptableGraph* InGraph)
	: Graph(InGraph)
{
}

FText FScriptableGraphDefinitionsSource::GetTitle() const
{
	return FText::Format(LOCTEXT("GraphTitle", "{0}: Context & Locals"), FText::FromString(GetNameSafe(Graph.Get())));
}

UPackage* FScriptableGraphDefinitionsSource::GetPackage() const
{
	const UScriptableGraph* Current = Graph.Get();
	return Current ? Current->GetPackage() : nullptr;
}

TArray<FKzParamDef> FScriptableGraphDefinitionsSource::GetContext() const
{
	const UScriptableGraph* Current = Graph.Get();
	return Current ? Current->Context : TArray<FKzParamDef>();
}

void FScriptableGraphDefinitionsSource::SetContext(const TArray<FKzParamDef>& Entries)
{
	if (UScriptableGraph* Current = Graph.Get())
	{
		Current->Context = Entries;
	}
}

TArray<FKzNamedVariant>* FScriptableGraphDefinitionsSource::GetLocals() const
{
	UScriptableGraph* Current = Graph.Get();
	return Current ? &Current->Locals : nullptr;
}

TArray<FName>* FScriptableGraphDefinitionsSource::GetOutputs() const
{
	UScriptableGraph* Current = Graph.Get();
	return Current ? &Current->Outputs : nullptr;
}

TArray<FName> FScriptableGraphDefinitionsSource::GetReservedNames(ETab Tab) const
{
	// Pins every Exit and SubGraph node already has.
	if (Tab == ETab::Outputs)
	{
		return { UScriptableNode_Exit::FinishedOutputName, UScriptableNode_Exit::CancelledOutputName, UScriptableNode::StoppedOutputName };
	}
	return {};
}

void FScriptableGraphDefinitionsSource::BeginChange(ETab Tab)
{
	if (UScriptableGraph* Current = Graph.Get())
	{
		Current->Modify();
	}
}

void FScriptableGraphDefinitionsSource::EndChange(ETab Tab)
{
	UScriptableGraph* Current = Graph.Get();
	if (!Current)
	{
		return;
	}

	// The graph rebuilds its bags and re-bakes its nodes from here, and the graph editor rebuilds its Exit nodes from the same event.
	const FName PropertyName = Tab == ETab::Locals ? GET_MEMBER_NAME_CHECKED(UScriptableGraph, Locals)
		: Tab == ETab::Outputs ? GET_MEMBER_NAME_CHECKED(UScriptableGraph, Outputs)
		: GET_MEMBER_NAME_CHECKED(UScriptableGraph, Context);
	FPropertyChangedEvent Event(FindFProperty<FProperty>(UScriptableGraph::StaticClass(), PropertyName), EPropertyChangeType::ValueSet);
	Current->PostEditChangeProperty(Event);

	if (Tab == ETab::Locals)
	{
		SyncLocalTypes();
	}
}

void FScriptableGraphDefinitionsSource::ForEachObjectInScope(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const
{
	UScriptableGraph* Current = Graph.Get();
	if (!Current)
	{
		return;
	}

	for (UScriptableNode* Node : Current->Nodes)
	{
		if (!Node)
		{
			continue;
		}

		VisitObject(*Node, Tab, Visit);
		const UScriptableNode_Task* TaskNode = Cast<UScriptableNode_Task>(Node);
		if (TaskNode && TaskNode->Task)
		{
			VisitObject(*TaskNode->Task, Tab, Visit);
		}
	}
}

void FScriptableGraphDefinitionsSource::RedirectReferences(ETab Tab, FName OldName, FName NewName)
{
	UScriptableGraph* Current = Graph.Get();
	if (Tab != ETab::Outputs || !Current)
	{
		FScriptableDefinitionsSource::RedirectReferences(Tab, OldName, NewName);
		return;
	}

	for (UScriptableNode* Node : Current->Nodes)
	{
		UScriptableNode_Finish* Finish = Cast<UScriptableNode_Finish>(Node);
		if (Finish && Finish->OutputName == OldName)
		{
			Finish->Modify();
			Finish->OutputName = NewName;
		}
	}

	// BeginChange snapshot the wires with the graph; undo rebuilds the ed-graph from them.
	for (FScriptableGraphConnection& Wire : Current->Connections)
	{
		if (ScriptableDefinitionsSource::IsOutputWire(*Current, Wire, OldName))
		{
			Wire.From.PinName = NewName;
		}
	}

	// The Exit ed-node keeps its links through the rebuild only if its pin already has the new name.
	if (Current->EdGraph)
	{
		for (UEdGraphNode* EdNode : Current->EdGraph->Nodes)
		{
			const UScriptableEdGraphNode* ScriptableEdNode = Cast<UScriptableEdGraphNode>(EdNode);
			if (!ScriptableEdNode || !ScriptableEdNode->GetRuntimeNode() || !ScriptableEdNode->GetRuntimeNode()->IsA<UScriptableNode_Exit>())
			{
				continue;
			}
			if (UEdGraphPin* Pin = EdNode->FindPin(OldName, EGPD_Output))
			{
				Pin->PinName = NewName;
			}
		}
	}
}

int32 FScriptableGraphDefinitionsSource::CountReferences(ETab Tab, FName Name) const
{
	const UScriptableGraph* Current = Graph.Get();
	if (Tab != ETab::Outputs || !Current)
	{
		return FScriptableDefinitionsSource::CountReferences(Tab, Name);
	}

	int32 Count = 0;
	for (const UScriptableNode* Node : Current->Nodes)
	{
		const UScriptableNode_Finish* Finish = Cast<UScriptableNode_Finish>(Node);
		Count += Finish && Finish->OutputName == Name ? 1 : 0;
	}
	for (const FScriptableGraphConnection& Wire : Current->Connections)
	{
		Count += ScriptableDefinitionsSource::IsOutputWire(*Current, Wire, Name) ? 1 : 0;
	}
	return Count;
}

#undef LOCTEXT_NAMESPACE