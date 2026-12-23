// Copyright 2026 kirzo

#pragma once

#include "CoreMinimal.h"
#include "Core/KzNamedVariant.h"
#include "Core/KzParamDef.h"
#include "PropertyBindingPath.h"

class IPropertyHandle;
class UScriptableGraph;
class UScriptableObject;
struct FScriptableContainer;

enum class EScriptableDefinitionsTab : uint8
{
	Context,
	Locals,
	Outputs
};

/** What the definitions editor edits: the Context and Locals of a container or a graph and a graph's Outputs, what uses them, and how their owners hear of a change. Renames are only redirected here. */
class FScriptableDefinitionsSource
{
public:
	using ETab = EScriptableDefinitionsTab;

	virtual ~FScriptableDefinitionsSource() = default;

	/** False once an owner is gone, or when there is nothing single to edit. */
	virtual bool IsValid() const = 0;

	/** Identifies what is edited, so a second window on it brings back the first. */
	virtual const void* GetKey() const = 0;

	virtual FText GetTitle() const = 0;

	/** The package the values live in. */
	virtual UPackage* GetPackage() const = 0;

	virtual TArray<FKzParamDef> GetContext() const = 0;

	/** Replaces the Context entries, kept in this order; only between BeginChange and EndChange. */
	virtual void SetContext(const TArray<FKzParamDef>& Entries) = 0;

	virtual TArray<FKzNamedVariant>* GetLocals() const = 0;

	/** The graph's completion outputs; none for a container, which then shows no Outputs tab. */
	virtual TArray<FName>* GetOutputs() const { return nullptr; }

	/** Names the tab's entries can't take, being built in. */
	virtual TArray<FName> GetReservedNames(ETab Tab) const { return {}; }

	/** Snapshots the owners for undo before a change of the tab, and lets them and the objects reading it catch up after it. */
	virtual void BeginChange(ETab Tab) = 0;
	virtual void EndChange(ETab Tab) = 0;

	/** Visits each scriptable object that sees the tab's Context or Locals. */
	virtual void ForEachObjectInScope(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const = 0;

	/** Visits the same objects in the copies of the owners taking the change, as placed actors and child Blueprints do; only inside a change. */
	virtual void ForEachObjectInFollowers(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const {}

	/** Rewrites what names the entry, from OldName to NewName; only inside a change. For Context and Locals, the bindings and task fields reading it. */
	virtual void RedirectReferences(ETab Tab, FName OldName, FName NewName);

	/** How many places name the entry. */
	virtual int32 CountReferences(ETab Tab, FName Name) const;

	static const FGuid& GetSourceID(ETab Tab);

protected:
	/** Retypes the values written to the Locals after them; only inside a change. */
	void SyncLocalTypes() const;

	/** Visits the object, then the objects of the containers nested in it that share the tab's scope. */
	static void VisitObject(UScriptableObject& Object, ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit);

	/** Visits the scriptable objects in the container's arrays, each with its nested ones. */
	static void VisitContainer(FScriptableContainer& Container, const UScriptStruct* Struct, ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit);
};

/** A container behind a property handle: an FScriptableAction or FScriptableRequirement on an actor, a component or an asset. */
class FScriptableContainerDefinitionsSource : public FScriptableDefinitionsSource
{
public:
	explicit FScriptableContainerDefinitionsSource(const TSharedRef<IPropertyHandle>& InHandle);

	virtual bool IsValid() const override;
	virtual const void* GetKey() const override { return Container; }
	virtual FText GetTitle() const override;
	virtual UPackage* GetPackage() const override;
	virtual TArray<FKzParamDef> GetContext() const override;
	virtual void SetContext(const TArray<FKzParamDef>& Entries) override;
	virtual TArray<FKzNamedVariant>* GetLocals() const override;
	virtual void BeginChange(ETab Tab) override;
	virtual void EndChange(ETab Tab) override;
	virtual void ForEachObjectInScope(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const override;
	virtual void ForEachObjectInFollowers(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const override;

private:
	FScriptableContainer* GetContainer() const;

	/** The container in the same place of a copy of the owner; null if it isn't there. */
	FScriptableContainer* FindContainerIn(UObject& Copy) const;

	/** Visits the copies of the owner taking the change, with their container. */
	void ForEachFollower(TFunctionRef<void(UObject&, FScriptableContainer&)> Visit) const;

	TSharedPtr<IPropertyHandle> Handle;
	TArray<TWeakObjectPtr<UObject>> Owners;
	FScriptableContainer* Container = nullptr;
	const UScriptStruct* ContainerStruct = nullptr;

	/** Where the container is in its owner. */
	FPropertyBindingPath Path;

	/** Copies of the owner with the same entries as it when the change began. */
	TArray<TWeakObjectPtr<UObject>> Followers;
};

/** A graph asset, whose nodes and their tasks all see its Context and Locals. */
class FScriptableGraphDefinitionsSource : public FScriptableDefinitionsSource
{
public:
	explicit FScriptableGraphDefinitionsSource(UScriptableGraph* InGraph);

	virtual bool IsValid() const override { return Graph.IsValid(); }
	virtual const void* GetKey() const override { return Graph.Get(); }
	virtual FText GetTitle() const override;
	virtual UPackage* GetPackage() const override;
	virtual TArray<FKzParamDef> GetContext() const override;
	virtual void SetContext(const TArray<FKzParamDef>& Entries) override;
	virtual TArray<FKzNamedVariant>* GetLocals() const override;
	virtual TArray<FName>* GetOutputs() const override;
	virtual TArray<FName> GetReservedNames(ETab Tab) const override;
	virtual void BeginChange(ETab Tab) override;
	virtual void EndChange(ETab Tab) override;
	virtual void ForEachObjectInScope(ETab Tab, TFunctionRef<void(UScriptableObject&)> Visit) const override;

	/** Outputs are named by Finish nodes and by the wires leaving the Exit node's pins. */
	virtual void RedirectReferences(ETab Tab, FName OldName, FName NewName) override;
	virtual int32 CountReferences(ETab Tab, FName Name) const override;

private:
	TWeakObjectPtr<UScriptableGraph> Graph;
};