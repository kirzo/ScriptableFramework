// Copyright 2026 kirzo

#include "ScriptableActionTrackEditor.h"
#include "Framework/MultiBox/MultiBoxBuilder.h"
#include "ISequencer.h"
#include "ISequencerSection.h"
#include "MovieScene.h"
#include "MovieSceneSequence.h"
#include "MovieSceneTimeHelpers.h"
#include "MovieSceneToolHelpers.h"
#include "MVVM/Views/ViewUtilities.h"
#include "Rendering/DrawElements.h"
#include "ScopedTransaction.h"
#include "SequencerSectionPainter.h"
#include "Sequencer/ScriptableActionTrack.h"
#include "Styling/AppStyle.h"
#include "Styling/SlateIconFinder.h"

#define LOCTEXT_NAMESPACE "ScriptableActionTrackEditor"

namespace
{
	/** A section shows what its tasks do. One that runs once has a key at its first frame, its length being only room for that text. */
	class FScriptableActionSectionInterface : public FSequencerSection
	{
	public:
		using FSequencerSection::FSequencerSection;

		virtual FText GetSectionTitle() const override
		{
			const UScriptableActionSection* Section = GetActionSection();
			return Section ? Section->GetTitle() : FText::GetEmpty();
		}

		virtual FMargin GetContentPadding() const override
		{
			return RunsOnce() ? FMargin(16.0f, 6.0f, 4.0f, 6.0f) : FSequencerSection::GetContentPadding();
		}

		virtual int32 OnPaintSection(FSequencerSectionPainter& Painter) const override
		{
			if (!RunsOnce())
			{
				return FSequencerSection::OnPaintSection(Painter);
			}

			int32 LayerId = Painter.PaintSectionBackground(Painter.GetSectionColor() * 0.5f);
			const FVector2f KeySize(11.0f, 11.0f);
			const FVector2f KeyPosition(2.0f, (static_cast<float>(Painter.SectionGeometry.GetLocalSize().Y) - KeySize.Y) * 0.5f);
			FSlateDrawElement::MakeBox(Painter.DrawElements, ++LayerId, Painter.SectionGeometry.ToPaintGeometry(KeySize, FSlateLayoutTransform(KeyPosition)), FAppStyle::GetBrush("Sequencer.KeyDiamond"));
			return LayerId;
		}

	private:
		const UScriptableActionSection* GetActionSection() const { return Cast<UScriptableActionSection>(WeakSection.Get()); }

		bool RunsOnce() const
		{
			const UScriptableActionSection* Section = GetActionSection();
			return Section && Section->Run == EScriptableActionSectionRun::Once;
		}
	};
}

void FScriptableActionTrackEditor::OnInitialize()
{
	if (TSharedPtr<ISequencer> Sequencer = GetSequencer())
	{
		Sequencer->OnMovieSceneDataChanged().AddSP(this, &FScriptableActionTrackEditor::RefreshContexts);
	}
}

void FScriptableActionTrackEditor::OnRelease()
{
	if (TSharedPtr<ISequencer> Sequencer = GetSequencer())
	{
		Sequencer->OnMovieSceneDataChanged().RemoveAll(this);
	}
}

void FScriptableActionTrackEditor::RefreshContexts(EMovieSceneDataChangeType ChangeType)
{
	const UMovieScene* MovieScene = GetFocusedMovieScene();
	if (!MovieScene || MovieScene->IsReadOnly())
	{
		return;
	}

	for (UMovieSceneSection* Section : MovieScene->GetAllSections())
	{
		if (UScriptableActionSection* ActionSection = Cast<UScriptableActionSection>(Section))
		{
			ActionSection->RefreshContext();
		}
	}
}

FText FScriptableActionTrackEditor::GetDisplayName() const
{
	return LOCTEXT("DisplayName", "Scriptable Actions");
}

const FSlateBrush* FScriptableActionTrackEditor::GetIconBrush() const
{
	return FSlateIconFinder::FindIconBrushForClass(UScriptableActionTrack::StaticClass());
}

void FScriptableActionTrackEditor::BuildAddTrackMenu(FMenuBuilder& MenuBuilder)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddTrack", "Scriptable Actions"),
		LOCTEXT("AddTrackTooltip", "Runs scriptable actions at points and over ranges of the sequence, in game."),
		FSlateIconFinder::FindIconForClass(UScriptableActionTrack::StaticClass()),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableActionTrackEditor::AddTracks, TArray<FGuid>{ FGuid() })));
}

void FScriptableActionTrackEditor::BuildObjectBindingTrackMenu(FMenuBuilder& MenuBuilder, const TArray<FGuid>& ObjectBindings, const UClass* ObjectClass)
{
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddTrack", "Scriptable Actions"),
		LOCTEXT("AddObjectTrackTooltip", "Runs scriptable actions on this object, at points and over ranges of the sequence, in game."),
		FSlateIconFinder::FindIconForClass(UScriptableActionTrack::StaticClass()),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableActionTrackEditor::AddTracks, ObjectBindings)));
}

void FScriptableActionTrackEditor::AddTracks(TArray<FGuid> ObjectBindings)
{
	UMovieScene* MovieScene = GetFocusedMovieScene();
	TSharedPtr<ISequencer> Sequencer = GetSequencer();
	if (!Sequencer || !MovieScene || MovieScene->IsReadOnly()) return;

	const FScopedTransaction Transaction(LOCTEXT("AddTrackTransaction", "Add Scriptable Actions Track"));
	MovieScene->Modify();
	for (const FGuid& ObjectBinding : ObjectBindings)
	{
		UScriptableActionTrack* Track = ObjectBinding.IsValid() ? MovieScene->AddTrack<UScriptableActionTrack>(ObjectBinding) : MovieScene->AddTrack<UScriptableActionTrack>();
		if (Track)
		{
			Sequencer->OnAddTrack(Track, ObjectBinding);
		}
	}
}

TSharedPtr<SWidget> FScriptableActionTrackEditor::BuildOutlinerEditWidget(const FGuid& ObjectBinding, UMovieSceneTrack* Track, const FBuildEditWidgetParams& Params)
{
	const TWeakObjectPtr<UScriptableActionTrack> WeakTrack = Cast<UScriptableActionTrack>(Track);
	return UE::Sequencer::MakeAddButton(LOCTEXT("AddSection", "Action"), FOnGetContent::CreateSP(this, &FScriptableActionTrackEditor::BuildAddMenu, WeakTrack), Params.ViewModel);
}

TSharedRef<SWidget> FScriptableActionTrackEditor::BuildAddMenu(TWeakObjectPtr<UScriptableActionTrack> WeakTrack)
{
	FMenuBuilder MenuBuilder(true, nullptr);
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddOnce", "Once"),
		LOCTEXT("AddOnceTooltip", "Runs at this frame, and goes on by itself."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableActionTrackEditor::AddSection, WeakTrack, EScriptableActionSectionRun::Once)));
	MenuBuilder.AddMenuEntry(
		LOCTEXT("AddRange", "While Inside"),
		LOCTEXT("AddRangeTooltip", "Starts at this frame, and is stopped and undone at the end of its range."),
		FSlateIcon(),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableActionTrackEditor::AddSection, WeakTrack, EScriptableActionSectionRun::WhileInside)));
	return MenuBuilder.MakeWidget();
}

void FScriptableActionTrackEditor::AddSection(TWeakObjectPtr<UScriptableActionTrack> WeakTrack, EScriptableActionSectionRun Run)
{
	UScriptableActionTrack* Track = WeakTrack.Get();
	TSharedPtr<ISequencer> Sequencer = GetSequencer();
	const UMovieScene* MovieScene = GetFocusedMovieScene();
	if (!Track || !Sequencer || !MovieScene || MovieScene->IsReadOnly()) return;

	const FScopedTransaction Transaction(LOCTEXT("AddSectionTransaction", "Add Scriptable Action"));
	Track->Modify();

	UScriptableActionSection* Section = CastChecked<UScriptableActionSection>(Track->CreateNewSection());
	Section->Run = Run;

	const FFrameNumber Start = Sequencer->GetLocalTime().Time.FrameNumber;
	Section->SetRange(TRange<FFrameNumber>(Start, Start + MovieScene->GetTickResolution().AsFrameNumber(1.0)));
	Section->SetRowIndex(MovieSceneToolHelpers::FindAvailableRowIndex(Track, Section));
	Track->AddSection(*Section);

	Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemAdded);
	Sequencer->EmptySelection();
	Sequencer->SelectSection(Section);
	Sequencer->ThrobSectionSelection();
}

TSharedRef<ISequencerSection> FScriptableActionTrackEditor::MakeSectionInterface(UMovieSceneSection& SectionObject, UMovieSceneTrack& Track, FGuid ObjectBinding)
{
	return MakeShared<FScriptableActionSectionInterface>(SectionObject);
}

bool FScriptableActionTrackEditor::SupportsType(TSubclassOf<UMovieSceneTrack> Type) const
{
	return Type == UScriptableActionTrack::StaticClass();
}

bool FScriptableActionTrackEditor::SupportsSequence(UMovieSceneSequence* InSequence) const
{
	return InSequence && InSequence->IsTrackSupported(UScriptableActionTrack::StaticClass()) != ETrackSupport::NotSupported;
}

#undef LOCTEXT_NAMESPACE