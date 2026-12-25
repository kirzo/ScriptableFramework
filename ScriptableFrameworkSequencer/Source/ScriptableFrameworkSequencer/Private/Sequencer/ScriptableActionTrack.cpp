// Copyright 2026 kirzo

#include "Sequencer/ScriptableActionTrack.h"
#include "Bindings/MovieSceneReplaceableBinding.h"
#include "Bindings/ScriptablePropertyBindings.h"
#include "Core/KzBagOps.h"
#include "Engine/World.h"
#include "EntitySystem/MovieSceneSharedPlaybackState.h"
#include "Evaluation/IMovieSceneEvaluationHook.h"
#include "IMovieScenePlayer.h"
#include "LevelSequencePlayer.h"
#include "MovieScene.h"
#include "MovieSceneBindingReferences.h"
#include "MovieSceneCommonHelpers.h"
#include "MovieSceneSequence.h"
#include "ScriptableContext.h"
#include "ScriptableRuntimeData.h"
#include "ScriptableTasks/ScriptableActionRunner.h"
#include "ScriptableTasks/ScriptableTask.h"
#include "Sequencer/ScriptableSequenceSubsystem.h"
#include "UObject/ObjectSaveContext.h"
#include "UObject/UObjectHash.h"

#define LOCTEXT_NAMESPACE "ScriptableActionTrack"

namespace
{
	const FName SequencePlayerName(TEXT("SequencePlayer"));

	UScriptableSequenceSubsystem* GetSequenceSubsystem(const UE::MovieScene::FSharedPlaybackState& Playback)
	{
		const UObject* PlaybackContext = Playback.GetPlaybackContext();
		const UWorld* World = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;
		return World ? World->GetSubsystem<UScriptableSequenceSubsystem>() : nullptr;
	}
}

TArrayView<const FFrameNumber> UScriptableActionSection::GetTriggerTimes() const
{
	TriggerTime = HasStartFrame() ? GetInclusiveStartFrame() : FFrameNumber(0);
	return MakeArrayView(&TriggerTime, 1);
}

bool UScriptableActionSection::PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder)
{
	bRequiresTriggerHooks = Run == EScriptableActionSectionRun::Once;
	bRequiresRangedHook = !bRequiresTriggerHooks;
	return Super::PopulateEvaluationFieldImpl(EffectiveRange, InMetaData, OutFieldBuilder);
}

UScriptableActionRunner* UScriptableActionSection::RunAction(const TSharedRef<FSharedPlaybackState>& SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const
{
	UObject* PlaybackContext = SharedPlaybackState->GetPlaybackContext();
	const UWorld* World = PlaybackContext ? PlaybackContext->GetWorld() : nullptr;
	if (!World || !World->IsGameWorld() || Params.Context.GetStatus() != EMovieScenePlayerStatus::Playing || Params.Context.IsSilent())
	{
		return nullptr;
	}

	auto FindBound = [&](const FGuid& Id) -> UObject*
	{
		for (const TWeakObjectPtr<>& Object : SharedPlaybackState->FindBoundObjects(Id, Params.SequenceID))
		{
			if (Object.IsValid())
			{
				return Object.Get();
			}
		}
		return nullptr;
	};

	// An object that is not of the type the sequence was made with stays out
	FScriptableContext Context;
	KzBagOps::AddProperties(Context.GetBag(), Action.ContextDefinitions);
	for (const FScriptableSequenceBinding& Binding : Bindings)
	{
		Context.GetBag().SetValueObject(Binding.Name, FindBound(Binding.Id));
	}
	IMovieScenePlayer* Player = UE::MovieScene::FPlayerIndexPlaybackCapability::GetPlayer(SharedPlaybackState);
	Context.GetBag().SetValueObject(SequencePlayerName, Player ? Cast<ULevelSequencePlayer>(Player->AsUObject()) : nullptr);

	UObject* Owner = Params.ObjectBindingID.IsValid() ? FindBound(Params.ObjectBindingID) : nullptr;
	return FScriptableAction::RunCopy(Owner ? Owner : PlaybackContext, Action, Context);
}

void UScriptableActionSection::Trigger(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const
{
	RunAction(SharedPlaybackState, Params);
}

void UScriptableActionSection::Begin(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const
{
	Update(SharedPlaybackState, Params);
}

void UScriptableActionSection::Update(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const
{
	// Also here and not only on Begin: a sequence placed inside the range before it plays begins it without playing
	UScriptableSequenceSubsystem* Subsystem = GetSequenceSubsystem(*SharedPlaybackState);
	const void* Playback = &SharedPlaybackState.Get();
	if (!Subsystem || Subsystem->Ranges.ContainsByPredicate([&](const FScriptableSequenceRange& Range) { return Range.Is(this, Playback, Params.SequenceID); }))
	{
		return;
	}

	if (UScriptableActionRunner* Runner = RunAction(SharedPlaybackState, Params))
	{
		FScriptableSequenceRange& Range = Subsystem->Ranges.AddDefaulted_GetRef();
		Range.Runner = Runner;
		Range.Section = this;
		Range.Playback = Playback;
		Range.SequenceID = Params.SequenceID;
	}
}

void UScriptableActionSection::End(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const
{
	UScriptableSequenceSubsystem* Subsystem = GetSequenceSubsystem(*SharedPlaybackState);
	const int32 Index = Subsystem ? Subsystem->Ranges.IndexOfByPredicate([&](const FScriptableSequenceRange& Range) { return Range.Is(this, &SharedPlaybackState.Get(), Params.SequenceID); }) : INDEX_NONE;
	if (Index != INDEX_NONE)
	{
		UScriptableActionRunner* Runner = Subsystem->Ranges[Index].Runner;
		Subsystem->Ranges.RemoveAt(Index);
		if (Runner)
		{
			Runner->Reset();
		}
	}
}

#if WITH_EDITOR
FText UScriptableActionSection::GetTitle() const
{
	TArray<FText> Titles;
	for (const UScriptableTask* Task : Action.Tasks)
	{
		if (Task)
		{
			Titles.Add(Task->GetDisplayTitle());
		}
	}
	return Titles.IsEmpty() ? LOCTEXT("NoTasks", "Nothing yet") : FText::Join(INVTEXT(", "), Titles);
}

void UScriptableActionSection::RefreshContext()
{
	const UMovieSceneSequence* Sequence = GetTypedOuter<UMovieSceneSequence>();
	const UMovieScene* MovieScene = GetTypedOuter<UMovieScene>();
	const UMovieSceneTrack* Track = GetTypedOuter<UMovieSceneTrack>();
	if (!Sequence || !MovieScene || !Track || GIsTransacting)
	{
		return;
	}

	// The track's own object first: a task takes by default the first in the context that fits
	TArray<FGuid> Ids;
	FGuid TrackObject;
	if (MovieScene->FindTrackBinding(*Track, TrackObject))
	{
		Ids.Add(TrackObject);
	}
	for (const FMovieSceneBinding& Binding : MovieScene->GetBindings())
	{
		Ids.AddUnique(Binding.GetObjectGuid());
	}

	auto GetClassOf = [&](const FGuid& Id) -> const UClass*
	{
		const FMovieSceneBindingReferences* References = Sequence->GetBindingReferences();
		if (const UMovieSceneCustomBinding* Custom = References ? References->GetCustomBinding(Id, 0) : nullptr)
		{
			const UClass* Class = Custom->GetBoundObjectClass();
			// What it previews may not be what it finds in game: only what code can rely on
			while (Class && Custom->IsA<UMovieSceneReplaceableBindingBase>() && !Class->HasAnyClassFlags(CLASS_Native))
			{
				Class = Class->GetSuperClass();
			}
			return Class;
		}
		if (const FMovieScenePossessable* Possessable = const_cast<UMovieScene*>(MovieScene)->FindPossessable(Id))
		{
			return Possessable->GetPossessedObjectClass();
		}
		const FMovieSceneSpawnable* Spawnable = const_cast<UMovieScene*>(MovieScene)->FindSpawnable(Id);
		return Spawnable && Spawnable->GetObjectTemplate() ? Spawnable->GetObjectTemplate()->GetClass() : nullptr;
	};

	TArray<FScriptableSequenceBinding> NewBindings;
	TArray<FKzParamDef> Definitions;
	for (const FGuid& Id : Ids)
	{
		const UClass* Class = GetClassOf(Id);
		const FString DisplayName = FInstancedPropertyBag::SanitizePropertyName(MovieScene->GetObjectDisplayName(Id).ToString()).ToString();
		FName Name(*DisplayName);
		for (int32 Copy = 2; Name == SequencePlayerName || NewBindings.ContainsByPredicate([Name](const FScriptableSequenceBinding& Other) { return Other.Name == Name; }); ++Copy)
		{
			Name = *FString::Printf(TEXT("%s_%d"), *DisplayName, Copy);
		}
		NewBindings.Add({ Id, Name });
		Definitions.Emplace(Name, EPropertyBagPropertyType::Object, Class ? Class : UObject::StaticClass());
	}
	Definitions.Emplace(SequencePlayerName, EPropertyBagPropertyType::Object, ULevelSequencePlayer::StaticClass());

	if (NewBindings == Bindings && Definitions == Action.ContextDefinitions.Array())
	{
		return;
	}
	Modify();

	TMap<FName, FName> Renamed;
	for (const FScriptableSequenceBinding& Old : Bindings)
	{
		const FScriptableSequenceBinding* New = NewBindings.FindByPredicate([&Old](const FScriptableSequenceBinding& Other) { return Other.Id == Old.Id; });
		if (New && New->Name != Old.Name)
		{
			Renamed.Add(Old.Name, New->Name);
		}
	}
	if (!Renamed.IsEmpty())
	{
		TArray<UObject*> Inside;
		GetObjectsWithOuter(this, Inside);
		for (UObject* Object : Inside)
		{
			UScriptableObject* Scriptable = Cast<UScriptableObject>(Object);
			if (!Scriptable)
			{
				continue;
			}
			Scriptable->Modify();
			for (FScriptablePropertyBinding& Binding : Scriptable->GetPropertyBindings().Bindings)
			{
				const TArrayView<FPropertyBindingPathSegment> Segments = Binding.SourcePath.GetMutableSegments();
				const FName* NewName = Binding.SourceID == ScriptableBindingSources::ContextStructID && !Segments.IsEmpty() ? Renamed.Find(Segments[0].GetName()) : nullptr;
				if (NewName)
				{
					Segments[0].SetName(*NewName);
				}
			}
		}
	}

	Bindings = MoveTemp(NewBindings);
	Action.ContextDefinitions = TSet<FKzParamDef>(Definitions);
	Action.ConstructContext();
	UScriptableObject::BakeAutoBindingsIn(*this);
}

void UScriptableActionSection::PreSave(FObjectPreSaveContext SaveContext)
{
	RefreshContext();
	Super::PreSave(SaveContext);
}
#endif



void UScriptableActionTrack::AddSection(UMovieSceneSection& Section)
{
	if (UScriptableActionSection* ActionSection = Cast<UScriptableActionSection>(&Section))
	{
		Sections.Add(ActionSection);
#if WITH_EDITOR
		ActionSection->RefreshContext();
#endif
	}
}

bool UScriptableActionTrack::SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const
{
	return SectionClass == UScriptableActionSection::StaticClass();
}

UMovieSceneSection* UScriptableActionTrack::CreateNewSection()
{
	return NewObject<UScriptableActionSection>(this, NAME_None, RF_Transactional);
}

const TArray<UMovieSceneSection*>& UScriptableActionTrack::GetAllSections() const
{
	return Sections;
}

bool UScriptableActionTrack::HasSection(const UMovieSceneSection& Section) const
{
	return Sections.Contains(&Section);
}

bool UScriptableActionTrack::IsEmpty() const
{
	return Sections.IsEmpty();
}

void UScriptableActionTrack::RemoveSection(UMovieSceneSection& Section)
{
	Sections.Remove(&Section);
}

void UScriptableActionTrack::RemoveSectionAt(int32 SectionIndex)
{
	Sections.RemoveAt(SectionIndex);
	MovieSceneHelpers::SortConsecutiveSections(MutableView(Sections));
}

void UScriptableActionTrack::RemoveAllAnimationData()
{
	Sections.Empty();
}

#if WITH_EDITORONLY_DATA
FText UScriptableActionTrack::GetDefaultDisplayName() const
{
	return LOCTEXT("TrackName", "Scriptable Actions");
}
#endif

#undef LOCTEXT_NAMESPACE