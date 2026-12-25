// Copyright 2026 kirzo

#pragma once

#include "CoreMinimal.h"
#include "MovieSceneNameableTrack.h"
#include "ScriptableTasks/ScriptableAction.h"
#include "Sections/MovieSceneHookSection.h"
#include "ScriptableActionTrack.generated.h"

class UScriptableActionRunner;

UENUM()
enum class EScriptableActionSectionRun : uint8
{
	/** At its first frame, and then it goes on by itself. The length of the section is only room for its name. */
	Once,

	/** From its first frame, and it is stopped and undone at its last, or when the sequence stops. */
	WhileInside UMETA(DisplayName = "While Inside")
};

/** Something of the sequence the section's action can use, by name. */
USTRUCT()
struct FScriptableSequenceBinding
{
	GENERATED_BODY()

	UPROPERTY()
	FGuid Id;

	UPROPERTY()
	FName Name;

	bool operator==(const FScriptableSequenceBinding& Other) const { return Id == Other.Id && Name == Other.Name; }
};

/**
 * Runs a scriptable action from a sequence, in game and PIE. The action's context has everything bound in the sequence by its name there, with
 * the object the track is under first, and the SequencePlayer.
 */
UCLASS(MinimalAPI)
class UScriptableActionSection : public UMovieSceneHookSection
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Action")
	EScriptableActionSectionRun Run = EScriptableActionSectionRun::Once;

	UPROPERTY(EditAnywhere, Category = "Action", meta = (NoContextEdit))
	FScriptableAction Action;

	virtual TArrayView<const FFrameNumber> GetTriggerTimes() const override;

#if WITH_EDITOR
	/** What its tasks do, for the timeline. */
	SCRIPTABLEFRAMEWORKSEQUENCER_API FText GetTitle() const;

	/** Brings the action's context up to date with what is bound in the sequence. The tasks follow what was renamed. */
	SCRIPTABLEFRAMEWORKSEQUENCER_API void RefreshContext();

	virtual void PreSave(FObjectPreSaveContext SaveContext) override;
#endif

protected:
	virtual bool PopulateEvaluationFieldImpl(const TRange<FFrameNumber>& EffectiveRange, const FMovieSceneEvaluationFieldEntityMetaData& InMetaData, FMovieSceneEntityComponentFieldBuilder* OutFieldBuilder) override;

	virtual void Begin(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const override;
	virtual void Update(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const override;
	virtual void End(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const override;
	virtual void Trigger(TSharedRef<FSharedPlaybackState> SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const override;

private:
	/** What the context has, but for the sequence player. */
	UPROPERTY()
	TArray<FScriptableSequenceBinding> Bindings;

	mutable FFrameNumber TriggerTime;

	/** Null outside of a game, or while the sequence is not playing. */
	UScriptableActionRunner* RunAction(const TSharedRef<FSharedPlaybackState>& SharedPlaybackState, const UE::MovieScene::FEvaluationHookParams& Params) const;
};

/** Scriptable actions at points and over ranges of a sequence. Under an object, the tasks of its actions take that object by default. */
UCLASS(MinimalAPI)
class UScriptableActionTrack : public UMovieSceneNameableTrack
{
	GENERATED_BODY()

public:


	virtual void AddSection(UMovieSceneSection& Section) override;
	virtual bool SupportsType(TSubclassOf<UMovieSceneSection> SectionClass) const override;
	virtual UMovieSceneSection* CreateNewSection() override;
	virtual bool SupportsMultipleRows() const override { return true; }
	virtual const TArray<UMovieSceneSection*>& GetAllSections() const override;
	virtual bool HasSection(const UMovieSceneSection& Section) const override;
	virtual bool IsEmpty() const override;
	virtual void RemoveSection(UMovieSceneSection& Section) override;
	virtual void RemoveSectionAt(int32 SectionIndex) override;
	virtual void RemoveAllAnimationData() override;

#if WITH_EDITORONLY_DATA
	virtual FText GetDefaultDisplayName() const override;
#endif

private:
	UPROPERTY()
	TArray<TObjectPtr<UMovieSceneSection>> Sections;
};