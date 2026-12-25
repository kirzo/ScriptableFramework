// Copyright 2026 kirzo

#pragma once

#include "CoreMinimal.h"
#include "MovieSceneSequenceID.h"
#include "Subsystems/WorldSubsystem.h"
#include "ScriptableSequenceSubsystem.generated.h"

class UScriptableActionRunner;
class UScriptableActionSection;

/** An action that a range of a playing sequence started. */
USTRUCT()
struct FScriptableSequenceRange
{
	GENERATED_BODY()

	UPROPERTY()
	TObjectPtr<UScriptableActionRunner> Runner;

	UPROPERTY()
	TWeakObjectPtr<const UScriptableActionSection> Section;

	/** The playback it belongs to: the same sequence may be playing twice. */
	const void* Playback = nullptr;
	FMovieSceneSequenceID SequenceID;

	bool Is(const UScriptableActionSection* InSection, const void* InPlayback, FMovieSceneSequenceID InSequenceID) const
	{
		return Section == InSection && Playback == InPlayback && SequenceID == InSequenceID;
	}
};

/** Keeps the actions of the ranges playing in the world, finished or not, to undo them when their range ends. */
UCLASS()
class UScriptableSequenceSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	UPROPERTY(Transient)
	TArray<FScriptableSequenceRange> Ranges;
};