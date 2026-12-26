// Copyright 2026 kirzo

#pragma once

#include "CoreMinimal.h"
#include "ISequencer.h"
#include "MovieSceneTrackEditor.h"

class UScriptableActionTrack;
enum class EScriptableActionSectionRun : uint8;

/**
 * Sequencer's Scriptable Actions track, for the sequence or under one of its objects. Its "+" button adds an action at the current time, once or
 * over a range; the section's details have its tasks.
 */
class FScriptableActionTrackEditor : public FMovieSceneTrackEditor
{
public:
	explicit FScriptableActionTrackEditor(TSharedRef<ISequencer> InSequencer) : FMovieSceneTrackEditor(InSequencer) {}

	static TSharedRef<ISequencerTrackEditor> CreateTrackEditor(TSharedRef<ISequencer> InSequencer) { return MakeShared<FScriptableActionTrackEditor>(InSequencer); }

	virtual void OnInitialize() override;
	virtual void OnRelease() override;
	virtual FText GetDisplayName() const override;
	virtual const FSlateBrush* GetIconBrush() const override;
	virtual void BuildAddTrackMenu(FMenuBuilder& MenuBuilder) override;
	virtual void BuildObjectBindingTrackMenu(FMenuBuilder& MenuBuilder, const TArray<FGuid>& ObjectBindings, const UClass* ObjectClass) override;
	virtual TSharedPtr<SWidget> BuildOutlinerEditWidget(const FGuid& ObjectBinding, UMovieSceneTrack* Track, const FBuildEditWidgetParams& Params) override;
	virtual TSharedRef<ISequencerSection> MakeSectionInterface(UMovieSceneSection& SectionObject, UMovieSceneTrack& Track, FGuid ObjectBinding) override;
	virtual bool SupportsType(TSubclassOf<UMovieSceneTrack> Type) const override;
	virtual bool SupportsSequence(UMovieSceneSequence* InSequence) const override;

private:
	void AddTracks(TArray<FGuid> ObjectBindings);
	TSharedRef<SWidget> BuildAddMenu(TWeakObjectPtr<UScriptableActionTrack> WeakTrack);
	void AddSection(TWeakObjectPtr<UScriptableActionTrack> WeakTrack, EScriptableActionSectionRun Run);

	/** What is bound in the sequence may have changed, or its names. */
	void RefreshContexts(EMovieSceneDataChangeType ChangeType);
};