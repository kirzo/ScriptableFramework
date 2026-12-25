// Copyright 2026 kirzo

#include "ISequencerModule.h"
#include "Modules/ModuleManager.h"
#include "ScriptableActionTrackEditor.h"

class FScriptableFrameworkSequencerEditorModule : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		TrackEditorHandle = FModuleManager::LoadModuleChecked<ISequencerModule>(TEXT("Sequencer")).RegisterTrackEditor(FOnCreateTrackEditor::CreateStatic(&FScriptableActionTrackEditor::CreateTrackEditor));
	}

	virtual void ShutdownModule() override
	{
		if (ISequencerModule* SequencerModule = FModuleManager::GetModulePtr<ISequencerModule>(TEXT("Sequencer")))
		{
			SequencerModule->UnRegisterTrackEditor(TrackEditorHandle);
		}
	}

private:
	FDelegateHandle TrackEditorHandle;
};

IMPLEMENT_MODULE(FScriptableFrameworkSequencerEditorModule, ScriptableFrameworkSequencerEditor)