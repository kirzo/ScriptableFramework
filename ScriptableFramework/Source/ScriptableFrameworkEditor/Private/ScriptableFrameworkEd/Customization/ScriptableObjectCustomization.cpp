// Copyright 2026 kirzo

#include "ScriptableFrameworkEd/Customization/ScriptableObjectCustomization.h"
#include "ScriptableObject.h"
#include "Bindings/ScriptablePropertyBindings.h"
#include "ScriptablePropertyUtilities.h"
#include "PropertyBindingPath.h"
#include "PropertyBindingDataView.h"

#include "ScriptableTasks/ScriptableActionAsset.h"
#include "ScriptableConditions/ScriptableRequirementAsset.h"
#include "ScriptableNodes/ScriptableNode.h"

#include "ScriptableFrameworkEditorHelpers.h"
#include "ScriptableFrameworkEditorStyle.h"

#include "Widgets/SScriptableTypePicker.h"
#include "PropertyCustomizationHelpers.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/Images/SImage.h"
#include "Widgets/Input/SComboButton.h"

#include "Utils/KzEditorUtils.h"
#include "StructUtils/PropertyBag.h"
#include "PropertyBagDetails.h"

#include "DetailLayoutBuilder.h"
#include "DetailCategoryBuilder.h"
#include "DetailWidgetRow.h"
#include "IDetailChildrenBuilder.h"
#include "IDetailPropertyRow.h"
#include "IPropertyAccessEditor.h"
#include "IPropertyUtilities.h"
#include "Features/IModularFeatures.h"
#include "Styling/AppStyle.h"
#include "ScopedTransaction.h"
#include "EdGraphSchema_K2.h"
#include "StructUtils/InstancedStruct.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Misc/SecureHash.h"
#include "Misc/StringOutputDevice.h"

#include "HAL/PlatformApplicationMisc.h"
#include "Framework/Notifications/NotificationManager.h"
#include "Widgets/Notifications/SNotificationList.h"

#include "Modules/ModuleManager.h"
#include "PropertyEditorModule.h"

#define LOCTEXT_NAMESPACE "FScriptableObjectCustomization"

// ------------------------------------------------------------------------------------------------
// Helper Namespace for UI & Widgets (Local Implementation)
// ------------------------------------------------------------------------------------------------
namespace ScriptableBindingUI
{
	/** @return text describing the pin type, matches SPinTypeSelector. */
	FText GetPinTypeText(const FEdGraphPinType& PinType)
	{
		const FName PinSubCategory = PinType.PinSubCategory;
		const UObject* PinSubCategoryObject = PinType.PinSubCategoryObject.Get();
		if (PinSubCategory != UEdGraphSchema_K2::PSC_Bitmask && PinSubCategoryObject)
		{
			if (const UField* Field = Cast<const UField>(PinSubCategoryObject))
			{
				return Field->GetDisplayNameText();
			}
			return FText::FromString(PinSubCategoryObject->GetName());
		}

		return UEdGraphSchema_K2::GetCategoryText(PinType.PinCategory, NAME_None, true);
	}

	/** Caches binding data to avoid recalculating text/color every frame. */
	struct FCachedBindingData : public TSharedFromThis<FCachedBindingData>
	{
		TWeakObjectPtr<UScriptableObject> WeakScriptableObject;
		FPropertyBindingPath TargetPath;
		TSharedPtr<IPropertyHandle> PropertyHandle;
		TSharedPtr<IPropertyHandle> NotifierHandle;
		FProperty* DirectProperty = nullptr; // For dynamic variables without handle (PropertyBag)
		TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
		TWeakPtr<IPropertyUtilities> PropertyUtilities;

		FText Text;
		FText TooltipText;
		FLinearColor Color = FLinearColor::White;
		const FSlateBrush* Image = nullptr;
		bool bIsDataCached = false;

		FCachedBindingData(UScriptableObject* InObject, const FPropertyBindingPath& InTargetPath, TSharedPtr<IPropertyHandle> InHandle, TSharedPtr<IPropertyHandle> InNotifierHandle, const TArray<FPropertyBindingBindableStructDescriptor>& InStructs, TWeakPtr<IPropertyUtilities> InUtilities, FProperty* InDirectProperty = nullptr)
			: WeakScriptableObject(InObject)
			, TargetPath(InTargetPath)
			, PropertyHandle(InHandle)
			, NotifierHandle(InNotifierHandle)
			, DirectProperty(InDirectProperty)
			, AccessibleStructs(InStructs)
			, PropertyUtilities(InUtilities)
		{
		}

		// Helper to get the static or dynamic property safely
		FProperty* GetProperty() const
		{
			return PropertyHandle.IsValid() ? PropertyHandle->GetProperty() : DirectProperty;
		}

		void Invalidate()
		{
			bIsDataCached = false;
		}

		void UpdateData()
		{
			static const FName PropertyIcon(TEXT("Kismet.Tabs.Variables"));
			Text = FText::GetEmpty();
			TooltipText = FText::GetEmpty();
			Color = FLinearColor::White;
			Image = nullptr;

			const FProperty* Prop = GetProperty();
			if (!Prop) return;

			UScriptableObject* ScriptableObject = WeakScriptableObject.Get();
			if (!ScriptableObject) return;

			const FScriptablePropertyBindings& Bindings = ScriptableObject->GetPropertyBindings();

			const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
			FEdGraphPinType PinType;
			Schema->ConvertPropertyToPinType(Prop, PinType);

			if (Bindings.HasManualPropertyBinding(TargetPath)) // Bound
			{
				const FPropertyBindingPath* SourcePath = Bindings.GetPropertyBinding(TargetPath);
				if (SourcePath)
				{
					const FPropertyBindingBindableStructDescriptor* SourceDesc = AccessibleStructs.FindByPredicate([&](const FPropertyBindingBindableStructDescriptor& Desc) { return Desc.ID == SourcePath->GetStructID(); });

					bool bIsPathValid = false;
					bool bIsTypeCompatible = false;

					if (SourceDesc)
					{
						// Use Helper for validation
						const FProperty* SourceProp = nullptr;
						bIsPathValid = ScriptableFrameworkEditor::ValidateBindingPath(SourceDesc->Struct.Get(), SourcePath, SourceProp);

						if (bIsPathValid && SourceProp)
						{
							if (FScriptablePropertyUtilities::ArePropertiesCompatible(SourceProp, Prop))
							{
								bIsTypeCompatible = true;
							}
						}
					}

					if (!SourceDesc || !bIsPathValid)
					{
						TooltipText = LOCTEXT("BindingErrorTooltip", "ERROR: The source property or function is missing.");
						Image = FAppStyle::GetBrush("Icons.Error");
						Color = FLinearColor::Red;
					}
					else if (!bIsTypeCompatible)
					{
						TooltipText = LOCTEXT("BindingTypeMismatch", "ERROR: Type Mismatch (Source type changed).");
						Image = FAppStyle::GetBrush("Icons.Error");
						Color = FLinearColor::Red;
					}
					else
					{
						// Use Helper for clean string formatting
						FString DisplayString = SourceDesc->Name.ToString() + TEXT(".") + ScriptableFrameworkEditor::GetCleanBindingPathText(SourcePath).ToString();

						Text = FText::FromString(DisplayString);
						TooltipText = FText::Format(LOCTEXT("BindingTooltip", "Bound to {0}"), Text);
						Image = FAppStyle::GetBrush(PropertyIcon);
						Color = Schema->GetPinTypeColor(PinType);
					}
				}
			}
			else // Unbound (or Auto-Bound)
			{
				Text = FText::GetEmpty();
				TooltipText = LOCTEXT("BindActionTooltip", "Bind this property to a value from the Context or a sibling node.");
				Image = FAppStyle::GetBrush(PropertyIcon);
				Color = Schema->GetPinTypeColor(PinType);
			}

			bIsDataCached = true;
		}

		void AddBinding(const TArray<FBindingChainElement>& InBindingChain)
		{
			if (InBindingChain.IsEmpty()) return;

			UScriptableObject* ScriptableObject = WeakScriptableObject.Get();
			if (!ScriptableObject) return;

			const int32 ContextIndex = InBindingChain[0].ArrayIndex;
			if (!AccessibleStructs.IsValidIndex(ContextIndex)) return;

			if (NotifierHandle.IsValid()) NotifierHandle->NotifyPreChange();

			FScopedTransaction Transaction(LOCTEXT("AddBinding", "Add Property Binding"));
			ScriptableObject->Modify();

			const FPropertyBindingBindableStructDescriptor& SelectedContext = AccessibleStructs[ContextIndex];

			TArray<FBindingChainElement> PropertyChain = InBindingChain;
			PropertyChain.RemoveAt(0);

			FPropertyBindingPath SourcePath;
			ScriptableFrameworkEditor::MakeStructPropertyPathFromBindingChain(SelectedContext.ID, PropertyChain, SourcePath);

			ScriptableObject->GetPropertyBindings().AddPropertyBinding(SourcePath, TargetPath);
			UpdateData();

			ScriptableObject->PostBindingChanged(TargetPath.NumSegments() > 0 ? TargetPath.GetSegment(TargetPath.NumSegments() - 1).GetName() : NAME_None);

			if (NotifierHandle.IsValid())
			{
				NotifierHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
				NotifierHandle->NotifyFinishedChangingProperties();
			}

			if (TSharedPtr<IPropertyUtilities> Utils = PropertyUtilities.Pin()) Utils->ForceRefresh();
		}

		void RemoveBinding()
		{
			UScriptableObject* ScriptableObject = WeakScriptableObject.Get();
			if (!ScriptableObject) return;

			if (NotifierHandle.IsValid()) NotifierHandle->NotifyPreChange();

			FScopedTransaction Transaction(LOCTEXT("RemoveBinding", "Remove Property Binding"));
			ScriptableObject->Modify();

			ScriptableObject->GetPropertyBindings().RemovePropertyBindings(TargetPath);
			UpdateData();

			ScriptableObject->PostBindingChanged(TargetPath.NumSegments() > 0 ? TargetPath.GetSegment(TargetPath.NumSegments() - 1).GetName() : NAME_None);

			if (NotifierHandle.IsValid())
			{
				NotifierHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
				NotifierHandle->NotifyFinishedChangingProperties();
			}

			if (TSharedPtr<IPropertyUtilities> Utils = PropertyUtilities.Pin()) Utils->ForceRefresh();
		}

		bool CanRemoveBinding() const
		{
			if (UScriptableObject* ScriptableObject = WeakScriptableObject.Get())
			{
				return ScriptableObject->GetPropertyBindings().HasManualPropertyBinding(TargetPath);
			}
			return false;
		}

		FText GetText() { if (!bIsDataCached) UpdateData(); return Text; }
		FText GetTooltipText() { if (!bIsDataCached) UpdateData(); return TooltipText; }
		FLinearColor GetColor() { if (!bIsDataCached) UpdateData(); return Color; }
		const FSlateBrush* GetImage() { if (!bIsDataCached) UpdateData(); return Image; }
	};

	/** Static helper to create the binding widget, shared between class methods and customization loop. */
	TSharedPtr<SWidget> CreateBindingWidget(TSharedPtr<IPropertyHandle> InPropertyHandle, TSharedPtr<FCachedBindingData> CachedData)
	{
		if (!IModularFeatures::Get().IsModularFeatureAvailable("PropertyAccessEditor"))
		{
			return SNullWidget::NullWidget;
		}

		TArray<FBindingContextStruct> Contexts;
		for (const FPropertyBindingBindableStructDescriptor& Desc : CachedData->AccessibleStructs)
		{
			if (Desc.IsValid())
			{
				FBindingContextStruct& ContextStruct = Contexts.AddDefaulted_GetRef();
				ContextStruct.DisplayText = FText::FromName(Desc.Name);
				ContextStruct.Struct = const_cast<UStruct*>(Desc.Struct.Get());
			}
		}

		FPropertyBindingWidgetArgs Args;
		Args.Property = CachedData->GetProperty();
		Args.bAllowPropertyBindings = true;
		Args.bGeneratePureBindings = true;
		Args.bAllowStructMemberBindings = true;
		Args.bAllowUObjectFunctions = true;
		Args.bAllowStructFunctions = true;
		Args.bAllowFunctionBindings = true;

		Args.OnCanBindToClass = FOnCanBindToClass::CreateLambda([](UClass* InClass) { return true; });

		Args.OnCanBindFunction = FOnCanBindFunction::CreateLambda([CachedData](UFunction* InFunction)
			{
				if (!InFunction) return false;

				// A. We only want "Pure" or "Const" functions (that return a value without execution pins)
				if (!InFunction->HasAnyFunctionFlags(FUNC_BlueprintPure | FUNC_Const))
				{
					return false;
				}

				bool bHasInputs = false;
				FProperty* ReturnProp = nullptr;

				// B. Scan the function's parameters
				for (TFieldIterator<FProperty> PropIt(InFunction); PropIt; ++PropIt)
				{
					if (PropIt->HasAnyPropertyFlags(CPF_ReturnParm))
					{
						// We found the return value (e.g., FVector in GetActorLocation)
						ReturnProp = *PropIt;
					}
					else if (PropIt->HasAnyPropertyFlags(CPF_Parm))
					{
						// It has input pins that would need to be filled manually. Discard it.
						bHasInputs = true;
					}
				}

				if (bHasInputs || !ReturnProp)
				{
					return false;
				}

				// C. Finally, check if the return type is compatible with our target property
				return FScriptablePropertyUtilities::ArePropertiesCompatible(ReturnProp, CachedData->GetProperty());
			});

		Args.OnCanBindToContextStructWithIndex = FOnCanBindToContextStructWithIndex::CreateLambda([CachedData](const UStruct* InStruct, int32 Index)
		{
			if (const FStructProperty* StructProp = CastField<FStructProperty>(CachedData->GetProperty()))
			{
				return StructProp->Struct == InStruct;
			}
			return false;
		});

		Args.OnCanBindPropertyWithBindingChain = FOnCanBindPropertyWithBindingChain::CreateLambda([CachedData](FProperty* InProperty, TArrayView<const FBindingChainElement> BindingChain)
		{
			// 1. Check the property itself (Leaf)
			if (InProperty->HasMetaData(TEXT("NoBinding")))
			{
				return false;
			}

			// 2. Check the hierarchy chain (Parents)
			// If any parent property in the path is marked as NoBinding, we block this child too.
			for (const FBindingChainElement& Element : BindingChain)
			{
				if (const FProperty* ChainProp = Element.Field.Get<FProperty>())
				{
					if (ChainProp->HasMetaData(TEXT("NoBinding")))
					{
						return false;
					}
				}
			}

			// 3. Scriptable sources expose only their Outputs: a node/task reads another object's
			// Output, never its Inputs or internals. Context-bag properties live on a plain struct
			// (no owner UClass), so they pass through untouched.
			{
				const FProperty* RootProp = BindingChain.Num() > 0 ? BindingChain[0].Field.Get<FProperty>() : InProperty;
				if (RootProp)
				{
					if (const UClass* OwnerClass = RootProp->GetOwnerClass())
					{
						if (OwnerClass->IsChildOf(UScriptableObject::StaticClass()) && !FScriptablePropertyUtilities::IsPropertyBindableOutput(RootProp))
						{
							return false;
						}
					}
				}
			}

			// 4. Check Type Compatibility
			return FScriptablePropertyUtilities::ArePropertiesCompatible(InProperty, CachedData->GetProperty());
		});

		Args.OnCanAcceptPropertyOrChildrenWithBindingChain = FOnCanAcceptPropertyOrChildrenWithBindingChain::CreateLambda([](FProperty* InProperty, TArrayView<const FBindingChainElement>)
		{
			return true;
		});

		Args.OnAddBinding = FOnAddBinding::CreateLambda([CachedData](FName InPropertyName, const TArray<FBindingChainElement>& InBindingChain)
		{
			if (CachedData) CachedData->AddBinding(InBindingChain);
		});

		Args.OnRemoveBinding = FOnRemoveBinding::CreateLambda([CachedData](FName)
		{
			if (CachedData) CachedData->RemoveBinding();
		});

		Args.OnCanRemoveBinding = FOnCanRemoveBinding::CreateLambda([CachedData](FName)
		{
			return CachedData ? CachedData->CanRemoveBinding() : false;
		});

		Args.CurrentBindingText = MakeAttributeLambda([CachedData]() { return CachedData->GetText(); });
		Args.CurrentBindingToolTipText = MakeAttributeLambda([CachedData]() { return CachedData->GetTooltipText(); });
		Args.CurrentBindingColor = MakeAttributeLambda([CachedData]() { return CachedData->GetColor(); });
		Args.CurrentBindingImage = MakeAttributeLambda([CachedData]() { return CachedData->GetImage(); });
		Args.BindButtonStyle = &FAppStyle::Get().GetWidgetStyle<FButtonStyle>("HoverHintOnly");

		IPropertyAccessEditor& PropertyAccessEditor = IModularFeatures::Get().GetModularFeature<IPropertyAccessEditor>("PropertyAccessEditor");
		return PropertyAccessEditor.MakePropertyBindingWidget(Contexts, Args);
	}

	void GenerateRowContent(UScriptableObject* ScriptableObject, FDetailWidgetRow& NodeRow, TSharedPtr<FCachedBindingData> CachedData)
	{
		if (!ScriptableObject || !CachedData.IsValid()) return;

		const FProperty* Prop = CachedData->GetProperty();
		if (!Prop) return;

		const UEdGraphSchema_K2* Schema = GetDefault<UEdGraphSchema_K2>();
		TSharedPtr<IPropertyHandle> PropertyHandle = CachedData->PropertyHandle;

		FEdGraphPinType PinType;
		Schema->ConvertPropertyToPinType(Prop, PinType);

		const FSlateBrush* Icon = FBlueprintEditorUtils::GetIconFromPin(PinType, true);
		FText Text = GetPinTypeText(PinType);
		FLinearColor IconColor = Schema->GetPinTypeColor(PinType);

		const bool bIsManuallyBound = ScriptableObject->GetPropertyBindings().HasManualPropertyBinding(CachedData->TargetPath);

		const bool bIsInputProperty = FScriptablePropertyUtilities::IsPropertyBindableInput(Prop);
		const bool bIsOutputProperty = FScriptablePropertyUtilities::IsPropertyBindableOutput(Prop);
		const bool bIsContextCategory = FScriptablePropertyUtilities::IsPropertyBindableContext(Prop);

		// Determine Pill styling
		FText Label;
		FText LabelToolTip;

		if (bIsInputProperty) { Label = LOCTEXT("LabelInput", "IN"); LabelToolTip = LOCTEXT("LabelInputToolTip", "This is an Input property. It is always expected to be bound to some other property."); }
		else if (bIsOutputProperty) { Label = LOCTEXT("LabelOutput", "OUT"); LabelToolTip = LOCTEXT("LabelOutputToolTip", "This is an Output property. The node will always set its value, other nodes can bind to it."); }
		else if (bIsContextCategory) { Label = LOCTEXT("LabelContext", "CONTEXT"); LabelToolTip = LOCTEXT("LabelContextToolTip", "This is a Context property. It is automatically connected to one of the Context objects, or can be overridden with property binding."); }

		TSharedPtr<SWidget> OriginalNameWidget = NodeRow.NameContent().Widget;
		TSharedPtr<SWidget> OriginalValueWidget = NodeRow.ValueContent().Widget;
		TSharedPtr<SWidget> OriginalExtensionWidget = NodeRow.ExtensionContent().Widget;

		// ---------------------------------------------------------
		// NAME CONTENT
		// ---------------------------------------------------------
		NodeRow.NameContent()
			[
				SNew(SHorizontalBox)

					// Name
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					[
						OriginalNameWidget.IsValid() ? OriginalNameWidget.ToSharedRef() : SNullWidget::NullWidget
					]

					// Pill (IN/OUT/CONTEXT)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.VAlign(VAlign_Center)
					.Padding(4.0f, 0.0f)
					[
						SNew(SBorder)
							.Padding(FMargin(6.0f, 0.0f))
							.BorderImage(FScriptableFrameworkEditorStyle::Get().GetBrush("ScriptableFramework.Param.Background"))
							.Visibility(Label.IsEmpty() ? EVisibility::Collapsed : EVisibility::Visible)
							[
								SNew(STextBlock)
									.TextStyle(FScriptableFrameworkEditorStyle::Get(), "ScriptableFramework.Param.Label")
									.ColorAndOpacity(FStyleColors::Foreground)
									.Text(Label)
									.ToolTipText(LabelToolTip)
							]
					]
			];

		// ---------------------------------------------------------
		// VALUE CONTENT
		// ---------------------------------------------------------
		if (bIsOutputProperty || (bIsInputProperty && !bIsManuallyBound))
		{
			// Read-Only Pin Display
			NodeRow.ValueContent()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(4.0f, 0.0f)
						[
							SNew(SImage)
								.Image(Icon)
								.ColorAndOpacity(IconColor)
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							SNew(STextBlock)
								.Font(IDetailLayoutBuilder::GetDetailFont())
								.ColorAndOpacity(FSlateColor::UseForeground())
								.Text(Text)
						]
				];
		}
		else if (!bIsManuallyBound)
		{
			// Unbound: Auto-Link vs Default Editable Widget
			if (bIsContextCategory)
			{
				FPropertyBindingPath AutoBindingPath;
				if (FScriptablePropertyUtilities::FindAutoBindingPath(Prop, CachedData->AccessibleStructs, AutoBindingPath))
				{
					const FName BoundParamName = AutoBindingPath.GetSegment(AutoBindingPath.NumSegments() - 1).GetName();
					NodeRow.ValueContent()
						[
							SNew(SHorizontalBox)
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.0f, 0.0f)
								[
									SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.Link"))
										.ColorAndOpacity(IconColor)
								]
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
										.Font(IDetailLayoutBuilder::GetDetailFont())
										.ColorAndOpacity(FSlateColor::UseForeground())
										.Text(FText::FromName(BoundParamName))
										.ToolTipText(FText::Format(LOCTEXT("AutoBoundTooltip", "Connected to Context {0}"), FText::FromName(BoundParamName)))
								]
						];
				}
				else
				{
					NodeRow.ValueContent()
						[
							SNew(SHorizontalBox)
								.ToolTipText(LOCTEXT("ContextWarningTooltip", "Could not connect Context property automatically."))
								+ SHorizontalBox::Slot()
								.AutoWidth()
								.VAlign(VAlign_Center)
								.Padding(4.0f, 0.0f)
								[
									SNew(SImage)
										.Image(FAppStyle::GetBrush("Icons.Warning"))
										.ColorAndOpacity(IconColor)
								]
								+ SHorizontalBox::Slot()
								.FillWidth(1.0f)
								.VAlign(VAlign_Center)
								[
									SNew(STextBlock)
										.Font(IDetailLayoutBuilder::GetDetailFont())
										.ColorAndOpacity(FSlateColor::UseForeground())
										.Text(Prop->GetDisplayNameText())
								]
						];
				}
			}
			else
			{
				// Default Editable Widget
				NodeRow.ValueContent()
					[
						OriginalValueWidget.IsValid() ? OriginalValueWidget.ToSharedRef() : SNullWidget::NullWidget
					];
			}
		}
		else
		{
			// It IS manually bound. We must hide the default widget so it doesn't overlap the binding extension widget if any
			NodeRow.ValueContent()
				[
					SNullWidget::NullWidget
				];
		}

		// ---------------------------------------------------------
		// EXTENSION CONTENT
		// ---------------------------------------------------------
		if (!bIsOutputProperty)
		{
			NodeRow.ExtensionContent()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						.Padding(2.0f, 0.0f)
						[
							ScriptableBindingUI::CreateBindingWidget(PropertyHandle, CachedData).ToSharedRef()
						]
						+ SHorizontalBox::Slot()
						.AutoWidth()
						.VAlign(VAlign_Center)
						[
							OriginalExtensionWidget.IsValid() ? OriginalExtensionWidget.ToSharedRef() : SNullWidget::NullWidget
						]
				];
		}

		FIsResetToDefaultVisible IsResetVisible = FIsResetToDefaultVisible::CreateLambda([ScriptableObject, CachedData](TSharedPtr<IPropertyHandle> InHandle)
			{
				if (ScriptableObject && ScriptableObject->GetPropertyBindings().HasManualPropertyBinding(CachedData->TargetPath)) return true;
				return InHandle.IsValid() && InHandle->DiffersFromDefault();
			});

		FResetToDefaultHandler ResetHandler = FResetToDefaultHandler::CreateLambda([ScriptableObject, CachedData](TSharedPtr<IPropertyHandle> InHandle)
			{
				if (InHandle.IsValid())
				{
					InHandle->NotifyPreChange();
				}

				if (ScriptableObject)
				{
					FScopedTransaction Transaction(LOCTEXT("Reset", "Reset Property"));
					ScriptableObject->Modify();
					if (ScriptableObject->GetPropertyBindings().HasManualPropertyBinding(CachedData->TargetPath))
					{
						ScriptableObject->GetPropertyBindings().RemovePropertyBindings(CachedData->TargetPath);
						if (CachedData) CachedData->Invalidate();
						if (CachedData->PropertyUtilities.IsValid()) CachedData->PropertyUtilities.Pin()->ForceRefresh();
					}
				}

				if (InHandle.IsValid()) 
				{
					InHandle->ResetToDefault();
					InHandle->NotifyPostChange(EPropertyChangeType::ResetToDefault);
					InHandle->NotifyFinishedChangingProperties();
				}
			});

		NodeRow.OverrideResetToDefault(FResetToDefaultOverride::Create(IsResetVisible, ResetHandler));
	}

	void ModifyRow(UScriptableObject* ScriptableObject, IDetailPropertyRow& Row, TSharedPtr<FCachedBindingData> CachedData)
	{
		if (!ScriptableObject || !CachedData.IsValid()) return;

		// Keep the widgets a customization already built for the row, such as a bag member's name with its type and rename menu.
		TSharedPtr<SWidget> NameWidget, ValueWidget;
		EHorizontalAlignment NameAlignment = HAlign_Left;
		EHorizontalAlignment ValueAlignment = HAlign_Left;
		const FDetailWidgetDecl* CustomName = Row.CustomNameWidget();
		const FDetailWidgetDecl* CustomValue = Row.CustomValueWidget();
		if (CustomName && CustomValue)
		{
			NameWidget = CustomName->Widget;
			ValueWidget = CustomValue->Widget;
			NameAlignment = CustomName->HorizontalAlignment;
			ValueAlignment = CustomValue->HorizontalAlignment;
		}
		else
		{
			Row.GetDefaultWidgets(NameWidget, ValueWidget);
		}

		// Initialize custom row
		FDetailWidgetRow& NodeRow = Row.CustomWidget(true);

		NodeRow.NameContent().HAlign(NameAlignment)[NameWidget.IsValid() ? NameWidget.ToSharedRef() : SNullWidget::NullWidget];
		NodeRow.ValueContent().HAlign(ValueAlignment)[ValueWidget.IsValid() ? ValueWidget.ToSharedRef() : SNullWidget::NullWidget];

		GenerateRowContent(ScriptableObject, NodeRow, CachedData);
	}
}

// ------------------------------------------------------------------------------------------------
// FScriptableArrayBuilder
// ------------------------------------------------------------------------------------------------
class FScriptableArrayBuilder : public FDetailArrayBuilder
{
public:
	FScriptableArrayBuilder(TSharedRef<IPropertyHandle> InBaseProperty, UScriptableObject* InObject, const TArray<FPropertyBindingBindableStructDescriptor>& InStructs, TWeakPtr<IPropertyUtilities> InUtilities)
		: FDetailArrayBuilder(InBaseProperty, true, true, true)
		, ScriptableObject(InObject)
		, AccessibleStructs(InStructs)
		, PropertyUtilities(InUtilities)
	{
	}

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override
	{
		// 1. Generate the standard header (Name + "X elements" + Add/Clear buttons)
		FDetailArrayBuilder::GenerateHeaderRowContent(NodeRow);

		// 2. Inject Binding Logic into the header row
		if (UScriptableObject* Obj = ScriptableObject.Get())
		{
			TSharedPtr<IPropertyHandle> Handle = GetPropertyHandle();

			FPropertyBindingPath TargetPath;
			ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(Obj, Handle, TargetPath);

			TSharedPtr<ScriptableBindingUI::FCachedBindingData> CachedData =
				MakeShared<ScriptableBindingUI::FCachedBindingData>(Obj, TargetPath, Handle, Handle, AccessibleStructs, PropertyUtilities);

			ScriptableBindingUI::GenerateRowContent(Obj, NodeRow, CachedData);
		}
	}

private:
	TWeakObjectPtr<UScriptableObject> ScriptableObject;
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
	TWeakPtr<IPropertyUtilities> PropertyUtilities;
};

// ------------------------------------------------------------------------------------------------
// FScriptableStructBuilder
// ------------------------------------------------------------------------------------------------
class FScriptableStructBuilder : public IDetailCustomNodeBuilder
{
public:
	FScriptableStructBuilder(TSharedRef<IPropertyHandle> InHandle, UScriptableObject* InObj, FScriptableObjectCustomization* InCustomization, const TArray<FPropertyBindingBindableStructDescriptor>& InAccessibleStructs)
		: Handle(InHandle), Obj(InObj), Customization(InCustomization), AccessibleStructs(InAccessibleStructs) {
	}

	virtual void SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren) override {}

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override
	{
		FPropertyBindingPath TargetPath;
		ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(Obj, Handle, TargetPath);

		TSharedPtr<ScriptableBindingUI::FCachedBindingData> CachedData =
			MakeShared<ScriptableBindingUI::FCachedBindingData>(Obj, TargetPath, Handle, Handle, AccessibleStructs, Customization->GetPropertyUtilities());

		// Pre-fill with the default struct widgets
		NodeRow.NameContent()[Handle->CreatePropertyNameWidget()];
		NodeRow.ValueContent()[Handle->CreatePropertyValueWidget()];

		ScriptableBindingUI::GenerateRowContent(Obj, NodeRow, CachedData);
	}

	virtual void GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder) override
	{
		FPropertyBindingPath TargetPath;
		ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(Obj, Handle, TargetPath);

		// If the struct is entirely bound, we DO NOT generate its children properties
		if (Obj && Obj->GetPropertyBindings().HasPropertyBinding(TargetPath))
		{
			return;
		}

		uint32 NumChildren;
		if (Handle->GetNumChildren(NumChildren) == FPropertyAccess::Success)
		{
			for (uint32 i = 0; i < NumChildren; ++i)
			{
				TSharedRef<IPropertyHandle> ChildHandle = Handle->GetChildHandle(i).ToSharedRef();
				Customization->ProcessPropertyHandle(ChildHandle, ChildrenBuilder, Obj, AccessibleStructs);
			}
		}
	}

	virtual bool RequiresTick() const override { return false; }
	virtual FName GetName() const override { return Handle->GetProperty()->GetFName(); }
	virtual bool InitiallyCollapsed() const override { return true; }
	virtual TSharedPtr<IPropertyHandle> GetPropertyHandle() const override { return Handle; }

private:
	TSharedRef<IPropertyHandle> Handle;
	UScriptableObject* Obj;
	FScriptableObjectCustomization* Customization;
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
};

// ------------------------------------------------------------------------------------------------
// FPropertyBagBindingsBuilder
// ------------------------------------------------------------------------------------------------
/**
 * Fallback "Dynamic X Bindings" section for bags hidden INSIDE foreign structs (e.g.
 * FStateTreeReference), whose rows are drawn by their own customization and cannot be hooked.
 * Bags declared directly on a UScriptableObject use FScriptableBagBuilder instead, which puts the
 * binding UI straight on each member row.
 */
class FPropertyBagBindingsBuilder : public IDetailCustomNodeBuilder
{
public:
	FPropertyBagBindingsBuilder(TSharedRef<IPropertyHandle> InParentHandle, TSharedRef<IPropertyHandle> InBagHandle, UScriptableObject* InObj, const TArray<FPropertyBindingBindableStructDescriptor>& InAccessibleStructs, TWeakPtr<IPropertyUtilities> InUtils)
		: ParentHandle(InParentHandle), BagHandle(InBagHandle), Obj(InObj), AccessibleStructs(InAccessibleStructs), PropertyUtilities(InUtils)
	{
		// Refresh the UI if any property in the parent struct changes (e.g. selecting a new StateTree)
		ParentHandle->SetOnChildPropertyValueChanged(FSimpleDelegate::CreateLambda([this]() { OnRegenerateChildren.ExecuteIfBound(); }));
	}

	virtual void SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren) override { OnRegenerateChildren = InOnRegenerateChildren; }
	virtual bool RequiresTick() const override { return false; }
	virtual FName GetName() const override { return TEXT("DynamicPropertyBindings"); }
	virtual bool InitiallyCollapsed() const override { return false; }

	// Helper to check if we actually have properties to show
	bool HasAnyProperties() const
	{
		void* Data = nullptr;
		if (BagHandle->GetValueData(Data) == FPropertyAccess::Success && Data)
		{
			if (FInstancedPropertyBag* BagInstance = static_cast<FInstancedPropertyBag*>(Data))
			{
				if (const UPropertyBag* BagStruct = BagInstance->GetPropertyBagStruct())
				{
					return !BagStruct->GetPropertyDescs().IsEmpty();
				}
			}
		}
		return false;
	}

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override
	{
		// Do not draw the header if there are no dynamic parameters
		if (!HasAnyProperties()) return;

		FText DynamicTitle;

		// Check if the Bag is nested inside another struct (e.g., Parent="StateTree", Bag="Parameters")
		if (ParentHandle->GetProperty() != BagHandle->GetProperty())
		{
			DynamicTitle = FText::Format(
				LOCTEXT("DynamicNestedBindingsFormat", "Dynamic {0} {1} Bindings"),
				ParentHandle->GetPropertyDisplayName(),
				BagHandle->GetPropertyDisplayName()
			);
		}
		else
		{
			// Direct PropertyBag case (e.g., just "MyBag" directly on the object)
			DynamicTitle = FText::Format(
				LOCTEXT("DynamicDirectBindingsFormat", "Dynamic {0} Bindings"),
				BagHandle->GetPropertyDisplayName()
			);
		}

		NodeRow.NameContent()
			[
				SNew(STextBlock)
					.Text(DynamicTitle)
					.Font(FAppStyle::GetFontStyle("PropertyWindow.BoldFont"))
			];
	}

	virtual void GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder) override
	{
		if (!Obj || !HasAnyProperties()) return;

		// Extract the raw FInstancedPropertyBag memory
		void* Data = nullptr;
		if (BagHandle->GetValueData(Data) != FPropertyAccess::Success || !Data) return;

		FInstancedPropertyBag* BagInstance = static_cast<FInstancedPropertyBag*>(Data);
		const UPropertyBag* BagStruct = BagInstance->GetPropertyBagStruct();
		if (!BagStruct) return;

		FPropertyBindingPath BasePath;
		ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(Obj, BagHandle, BasePath);

		// Iterate through the dynamically generated properties in the bag
		for (const FPropertyBagPropertyDesc& Desc : BagStruct->GetPropertyDescs())
		{
			FPropertyBindingPath TargetPath = BasePath;

			FString PathStr = TargetPath.ToString();
			if (!PathStr.IsEmpty())
			{
				PathStr += TEXT(".");
			}
			PathStr += Desc.Name.ToString();

			// Rebuild the path with the newly appended segment
			TargetPath.FromString(PathStr);

			// Pass the cached dynamic FProperty pointer instead of a Handle
			TSharedPtr<ScriptableBindingUI::FCachedBindingData> CachedData =
				MakeShared<ScriptableBindingUI::FCachedBindingData>(Obj, TargetPath, TSharedPtr<IPropertyHandle>(), BagHandle, AccessibleStructs, PropertyUtilities, const_cast<FProperty*>(Desc.CachedProperty));

			TSharedPtr<SWidget> BindingWidget = ScriptableBindingUI::CreateBindingWidget(nullptr, CachedData);

			// Draw a custom row for the dynamic property binding
			FDetailWidgetRow& Row = ChildrenBuilder.AddCustomRow(FText::FromName(Desc.Name));
			Row.NameContent()
				[
					SNew(STextBlock)
						.Text(FText::FromName(Desc.Name))
						.Font(FAppStyle::GetFontStyle("PropertyWindow.NormalFont"))
				]
				.ExtensionContent()
				[
					SNew(SHorizontalBox)
						+ SHorizontalBox::Slot().AutoWidth().VAlign(VAlign_Center).Padding(2.0f, 0.0f)
						[
							BindingWidget.ToSharedRef()
						]
				];
		}
	}

private:
	TSharedRef<IPropertyHandle> ParentHandle;
	TSharedRef<IPropertyHandle> BagHandle;
	UScriptableObject* Obj;
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
	TWeakPtr<IPropertyUtilities> PropertyUtilities;
	FSimpleDelegate OnRegenerateChildren;
};

// ------------------------------------------------------------------------------------------------
// FScriptableBagInstanceDataDetails
// ------------------------------------------------------------------------------------------------
/**
 * Property bag children with the binding UI injected straight onto each dynamic member row, so a
 * bag member binds exactly like a regular property. Engine hook: FPropertyBagInstanceDataDetails
 * calls OnChildRowAdded for every member row it generates.
 */
class FScriptableBagInstanceDataDetails : public FPropertyBagInstanceDataDetails
{
public:
	FScriptableBagInstanceDataDetails(const FConstructParams& ConstructParams, UScriptableObject* InObj, const TArray<FPropertyBindingBindableStructDescriptor>& InAccessibleStructs)
		: FPropertyBagInstanceDataDetails(ConstructParams)
		, Obj(InObj)
		, AccessibleStructs(InAccessibleStructs)
	{
		ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(InObj, ConstructParams.BagStructProperty.ToSharedRef(), BasePath);
	}

	virtual void OnChildRowAdded(IDetailPropertyRow& ChildRow) override
	{
		FPropertyBagInstanceDataDetails::OnChildRowAdded(ChildRow);

		UScriptableObject* ScriptableObject = Obj.Get();
		TSharedPtr<IPropertyHandle> ChildHandle = ChildRow.GetPropertyHandle();
		if (!ScriptableObject || !ChildHandle.IsValid() || !ChildHandle->GetProperty()) return;

		// Bag members live in instance memory, so the handle chain cannot produce the full path:
		// extend the bag's own path with the member name (the same scheme the runtime resolver walks).
		FPropertyBindingPath TargetPath = BasePath;
		FString PathStr = TargetPath.ToString();
		if (!PathStr.IsEmpty())
		{
			PathStr += TEXT(".");
		}
		PathStr += ChildHandle->GetProperty()->GetName();
		TargetPath.FromString(PathStr);

		TSharedPtr<ScriptableBindingUI::FCachedBindingData> CachedData =
			MakeShared<ScriptableBindingUI::FCachedBindingData>(ScriptableObject, TargetPath, ChildHandle, BagStructProperty, AccessibleStructs, PropUtils);

		ScriptableBindingUI::ModifyRow(ScriptableObject, ChildRow, CachedData);
	}

private:
	TWeakObjectPtr<UScriptableObject> Obj;
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
	FPropertyBindingPath BasePath;
};

// ------------------------------------------------------------------------------------------------
// FScriptableBagBuilder
// ------------------------------------------------------------------------------------------------
/**
 * Renders a bag declared directly on a UScriptableObject: replicates FPropertyBagDetails' header
 * (name + add-property button when the layout is editable) and hosts the binding-aware children.
 */
class FScriptableBagBuilder : public IDetailCustomNodeBuilder
{
public:
	FScriptableBagBuilder(TSharedRef<IPropertyHandle> InBagHandle, UScriptableObject* InObj, const TArray<FPropertyBindingBindableStructDescriptor>& InAccessibleStructs, TSharedPtr<IPropertyUtilities> InPropertyUtilities)
		: BagHandle(InBagHandle)
		, Obj(InObj)
		, AccessibleStructs(InAccessibleStructs)
		, PropertyUtilities(InPropertyUtilities)
	{
		const FProperty* MetaDataProperty = BagHandle->GetMetaDataProperty();
		bFixedLayout = MetaDataProperty && MetaDataProperty->HasMetaData(TEXT("FixedLayout"));

		// Regenerate when the bag shape changes (e.g. picking a new function re-syncs the parameters).
		BagHandle->SetOnPropertyValueChanged(FSimpleDelegate::CreateLambda([this]() { OnRegenerateChildren.ExecuteIfBound(); }));
	}

	virtual void SetOnRebuildChildren(FSimpleDelegate InOnRegenerateChildren) override { OnRegenerateChildren = InOnRegenerateChildren; }
	virtual bool RequiresTick() const override { return false; }
	virtual FName GetName() const override { return BagHandle->GetProperty() ? BagHandle->GetProperty()->GetFName() : FName(TEXT("ScriptableBag")); }
	virtual bool InitiallyCollapsed() const override { return false; }
	virtual TSharedPtr<IPropertyHandle> GetPropertyHandle() const override { return BagHandle; }

	virtual void GenerateHeaderRowContent(FDetailWidgetRow& NodeRow) override
	{
		NodeRow.NameContent()
			[
				BagHandle->CreatePropertyNameWidget()
			];

		const TSharedRef<SHorizontalBox> Buttons = SNew(SHorizontalBox);
		if (!bFixedLayout)
		{
			Buttons->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				[
					FPropertyBagDetails::MakeAddPropertyWidget(BagHandle, PropertyUtilities).ToSharedRef()
				];
		}
		if (const UFunction* AddFrom = GetAddFromFunction())
		{
			Buttons->AddSlot()
				.AutoWidth()
				.VAlign(VAlign_Center)
				.Padding(4.0f, 0.0f, 0.0f, 0.0f)
				[
					MakeAddFromButton(AddFrom)
				];
		}
		NodeRow.ValueContent()
			.VAlign(VAlign_Center)
			[
				Buttons
			];
	}

	virtual void GenerateChildContent(IDetailChildrenBuilder& ChildrenBuilder) override
	{
		FPropertyBagInstanceDataDetails::FConstructParams Params;
		Params.BagStructProperty = BagHandle;
		Params.PropUtils = PropertyUtilities;
		Params.ChildRowFeatures = bFixedLayout ? EPropertyBagChildRowFeatures::Fixed : EPropertyBagChildRowFeatures::Default;

		ChildrenBuilder.AddCustomBuilder(MakeShared<FScriptableBagInstanceDataDetails>(Params, Obj.Get(), AccessibleStructs));
	}

private:
	/** The object's function the bag's AddFrom metadata names: one object parameter, whose class the button picks assets of. */
	const UFunction* GetAddFromFunction() const
	{
		const FProperty* MetaDataProperty = BagHandle->GetMetaDataProperty();
		const UScriptableObject* Object = Obj.Get();
		const UFunction* Function = MetaDataProperty && Object && MetaDataProperty->HasMetaData(TEXT("AddFrom")) ? Object->FindFunction(FName(MetaDataProperty->GetMetaData(TEXT("AddFrom")))) : nullptr;
		return Function && Function->NumParms == 1 && CastField<FObjectPropertyBase>(Function->PropertyLink) ? Function : nullptr;
	}

	/** A dropdown of the assets the function takes: picking one calls it, as one undoable change of the bag. */
	TSharedRef<SWidget> MakeAddFromButton(const UFunction* Function)
	{
		const FObjectPropertyBase* Param = CastFieldChecked<FObjectPropertyBase>(Function->PropertyLink);
		const UClass* AssetClass = Param->PropertyClass;
		const FName FunctionName = Function->GetFName();

		return SNew(SComboButton)
			.ComboButtonStyle(FAppStyle::Get(), "SimpleComboButton")
			.HasDownArrow(false)
			.ToolTipText(FText::Format(LOCTEXT("AddFromTooltip", "Add the parameters of a {0}"), AssetClass->GetDisplayNameText()))
			.ButtonContent()
			[
				SNew(SImage)
				.Image(FAppStyle::GetBrush("Icons.Import"))
				.ColorAndOpacity(FSlateColor::UseForeground())
			]
			.OnGetMenuContent_Lambda([this, AssetClass, FunctionName]()
			{
				// Typed arrays, or the overload with an AllowCopyPaste bool in third place takes the class list for it.
				const TArray<const UClass*> AllowedClasses = { AssetClass };
				return PropertyCustomizationHelpers::MakeAssetPickerWithMenu(FAssetData(), /*bAllowClear=*/false, AllowedClasses, TArray<UFactory*>(), FOnShouldFilterAsset(),
					FOnAssetSelected::CreateLambda([this, FunctionName](const FAssetData& AssetData)
					{
						UScriptableObject* Object = Obj.Get();
						UObject* Asset = AssetData.GetAsset();
						UFunction* Function = Object ? Object->FindFunction(FunctionName) : nullptr;
						if (!Function || !Asset)
						{
							return;
						}

						const FScopedTransaction Transaction(FText::Format(LOCTEXT("AddFromTransaction", "Add Parameters From {0}"), FText::FromString(Asset->GetName())));
						BagHandle->NotifyPreChange();

						uint8* Params = static_cast<uint8*>(FMemory_Alloca(Function->ParmsSize));
						FMemory::Memzero(Params, Function->ParmsSize);
						CastFieldChecked<FObjectPropertyBase>(Function->PropertyLink)->SetObjectPropertyValue_InContainer(Params, Asset);
						Object->ProcessEvent(Function, Params);

						BagHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
						FSlateApplication::Get().DismissAllMenus();
					}),
					FSimpleDelegate());
			});
	}

	TSharedRef<IPropertyHandle> BagHandle;
	TWeakObjectPtr<UScriptableObject> Obj;
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
	TSharedPtr<IPropertyUtilities> PropertyUtilities;
	FSimpleDelegate OnRegenerateChildren;
	bool bFixedLayout = false;
};

// ------------------------------------------------------------------------------------------------
// FScriptableObjectCustomization Implementation
// ------------------------------------------------------------------------------------------------

void FScriptableObjectCustomization::CustomizeHeader(TSharedRef<IPropertyHandle> InPropertyHandle, FDetailWidgetRow& HeaderRow, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	InitCustomization(InPropertyHandle, CustomizationUtils);

	if (ScriptableObject.IsValid())
	{
		HeaderRow.OverrideResetToDefault(FResetToDefaultOverride::Create(
			FIsResetToDefaultVisible::CreateSP(this, &FScriptableObjectCustomization::IsResetToDefaultVisible),
			FResetToDefaultHandler::CreateSP(this, &FScriptableObjectCustomization::OnResetToDefault)
		));
	}

	// Border to capture mouse clicks on the row (used for right click menu).
	HeaderRow
		.NameContent()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SNew(SBorder)
				.BorderImage(FStyleDefaults::GetNoBrush())
				.Padding(0)
				.OnMouseButtonUp(this, &FScriptableObjectCustomization::OnRowMouseUp)
				[
					GetHeaderNameContent().ToSharedRef()
				]
		]
		.ValueContent()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SNew(SBorder)
				.BorderImage(FStyleDefaults::GetNoBrush())
				.Padding(0)
				.OnMouseButtonUp(this, &FScriptableObjectCustomization::OnRowMouseUp)
				[
					GetHeaderValueContent().ToSharedRef()
				]
		]
		.ExtensionContent()
		.HAlign(HAlign_Fill)
		.VAlign(VAlign_Fill)
		[
			SNew(SBorder)
				.BorderImage(FStyleDefaults::GetNoBrush())
				.Padding(0)
				.OnMouseButtonUp(this, &FScriptableObjectCustomization::OnRowMouseUp)
				[
					GetHeaderExtensionContent().ToSharedRef()
				]
		]
		.CopyAction(FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnCopyNode)))
		.PasteAction(FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnPasteNode)));
}

void FScriptableObjectCustomization::InitCustomization(TSharedRef<IPropertyHandle> InPropertyHandle, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyHandle = InPropertyHandle;
	PropertyUtilities = CustomizationUtils.GetPropertyUtilities();

	// Cache the base class now, while the handle is fresh. Deferred menus (the type picker) open later,
	// when the handle may be stale — re-deriving the class from it then can read a freed FProperty.
	CachedBaseClass = nullptr;
	if (const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(InPropertyHandle->GetProperty()))
	{
		CachedBaseClass = ObjectProperty->PropertyClass;
	}

	UObject* Object = nullptr;
	PropertyHandle->GetValue(Object);
	UScriptableObject* ScriptableObj = Cast<UScriptableObject>(Object);
	ScriptableObject = ScriptableObj; // Cache weak pointer

	if (ScriptableObj)
	{
		NodeDescription = ScriptableObj->GetClass()->GetToolTipText();
		NodeTitle = GetDisplayTitle();

		if (IsWrapperClass(ScriptableObj->GetClass()))
		{
			NodeTitle = ScriptableObj->GetDisplayTitle();
		}
		else
		{
			ScriptableObj->GetClass()->GetDisplayNameText();
		}
	}
	else
	{
		NodeTitle = FText::FromString(TEXT("None"));
	}
}

void FScriptableObjectCustomization::ProcessPropertyHandle(TSharedRef<IPropertyHandle> SubPropertyHandle, IDetailChildrenBuilder& ChildBuilder, UScriptableObject* Obj, const TArray<FPropertyBindingBindableStructDescriptor>& AccessibleStructs)
{
	if (!ScriptableFrameworkEditor::IsPropertyVisible(SubPropertyHandle))
	{
		return;
	}

	if (Obj && ScriptableFrameworkEditor::IsPropertyExtendable(SubPropertyHandle))
	{
		const FProperty* Prop = SubPropertyHandle->GetProperty();

		// Ensure the property pointer is valid before checking its type
		if (Prop)
		{
			if (Prop->IsA<FArrayProperty>())
			{
				TSharedRef<FScriptableArrayBuilder> ArrayBuilder = MakeShared<FScriptableArrayBuilder>(SubPropertyHandle, Obj, AccessibleStructs, GetPropertyUtilities());
				ArrayBuilder->OnGenerateArrayElementWidget(FOnGenerateArrayElementWidget::CreateSP(this, &FScriptableObjectCustomization::GenerateArrayElement));
				ChildBuilder.AddCustomBuilder(ArrayBuilder);
			}
			else if (Prop->IsA<FStructProperty>())
			{
				const FStructProperty* StructProp = CastFieldChecked<FStructProperty>(Prop);

				// 1. DIRECT PROPERTY BAG DETECTION
				// A bag declared on the scriptable object itself: rendered by our own builder so each
				// dynamic member row carries the binding UI directly (no side bindings section).
				if (StructProp->Struct->GetFName() == TEXT("InstancedPropertyBag"))
				{
					ChildBuilder.AddCustomBuilder(MakeShared<FScriptableBagBuilder>(SubPropertyHandle, Obj, AccessibleStructs, GetPropertyUtilities()));
					return;
				}

				FPropertyEditorModule& PropertyEditorModule = FModuleManager::GetModuleChecked<FPropertyEditorModule>("PropertyEditor");
				FCustomPropertyTypeLayoutMap EmptyLayoutMap;
				bool bHasCustomization = PropertyEditorModule.IsCustomizedStruct(StructProp->Struct, EmptyLayoutMap);

				FPropertyBindingPath TargetPath;
				ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(Obj, SubPropertyHandle, TargetPath);
				bool bIsBound = Obj->GetPropertyBindings().HasPropertyBinding(TargetPath);

				if (!bHasCustomization || bIsBound)
				{
					TSharedRef<FScriptableStructBuilder> StructBuilder = MakeShared<FScriptableStructBuilder>(SubPropertyHandle, Obj, this, AccessibleStructs);
					ChildBuilder.AddCustomBuilder(StructBuilder);
					return;
				}
				else
				{
					// Struct has native customization. Render normally.
					IDetailPropertyRow& Row = ChildBuilder.AddProperty(SubPropertyHandle);
					BindPropertyRow(Row, SubPropertyHandle, Obj);

					// 2. NESTED PROPERTY BAG DETECTION
					// For structs like FStateTreeReference that hide a PropertyBag inside them.
					// We use C++ reflection to find any internal bag and expose its dynamic variables.
					for (TFieldIterator<FProperty> It(StructProp->Struct); It; ++It)
					{
						if (const FStructProperty* InnerStructProp = CastField<FStructProperty>(*It))
						{
							if (InnerStructProp->Struct->GetFName() == TEXT("InstancedPropertyBag"))
							{
								TSharedPtr<IPropertyHandle> BagHandle = SubPropertyHandle->GetChildHandle(InnerStructProp->GetFName());
								if (BagHandle.IsValid())
								{
									// Pass SubPropertyHandle as the parent to track changes (e.g. StateTree asset swap)
									TSharedRef<FPropertyBagBindingsBuilder> BagBuilder = MakeShared<FPropertyBagBindingsBuilder>(SubPropertyHandle, BagHandle.ToSharedRef(), Obj, AccessibleStructs, PropertyUtilities);
									ChildBuilder.AddCustomBuilder(BagBuilder);
								}
							}
						}
					}

					return;
				}
			}
			else
			{
				IDetailPropertyRow& Row = ChildBuilder.AddProperty(SubPropertyHandle);
				BindPropertyRow(Row, SubPropertyHandle, Obj);
			}
		}
		else
		{
			// Fallback if property is null but handle exists
			ChildBuilder.AddProperty(SubPropertyHandle);
		}
	}
	else
	{
		ChildBuilder.AddProperty(SubPropertyHandle);
	}
}

TSharedPtr<SHorizontalBox> FScriptableObjectCustomization::GetHeaderNameContent()
{
	TSharedPtr<SHorizontalBox> NameBox = SNew(SHorizontalBox);

	const EVisibility EnableCheckboxVisibility = (ScriptableObject.IsValid() && !IsWrappedByGraphNode()) ? EVisibility::Visible : EVisibility::Collapsed;

	// CheckboxScriptableTask.h
	NameBox->AddSlot()
		.AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
		[
			SNew(SCheckBox)
				.Visibility(EnableCheckboxVisibility)
				.IsChecked(this, &FScriptableObjectCustomization::OnGetEnabled)
				.OnCheckStateChanged(this, &FScriptableObjectCustomization::OnSetEnabled)
				.ToolTipText(LOCTEXT("Toggle", "Enable/Disable"))
		];

	// The task or condition's icon, followed live so it changes with the picked class
	NameBox->AddSlot()
		.AutoWidth().Padding(0, 0, 4, 0).VAlign(VAlign_Center)
		[
			SNew(SImage)
				.Image_Lambda([this]()
				{
					const UScriptableObject* Obj = ScriptableObject.Get();
					FLinearColor Tint;
					return FScriptableFrameworkEditorStyle::GetScriptableObjectIcon(Obj ? Obj->GetClass() : nullptr, Tint).GetOptionalIcon();
				})
				.ColorAndOpacity_Lambda([this]()
				{
					const UScriptableObject* Obj = ScriptableObject.Get();
					FLinearColor Tint;
					FScriptableFrameworkEditorStyle::GetScriptableObjectIcon(Obj ? Obj->GetClass() : nullptr, Tint);
					return FSlateColor(Tint);
				})
				.Visibility_Lambda([this]()
				{
					const UScriptableObject* Obj = ScriptableObject.Get();
					FLinearColor Tint;
					return FScriptableFrameworkEditorStyle::GetScriptableObjectIcon(Obj ? Obj->GetClass() : nullptr, Tint).IsSet() ? EVisibility::Visible : EVisibility::Collapsed;
				})
		];

	// Title
	NameBox->AddSlot()
		.FillWidth(1.0f).VAlign(VAlign_Center)
		[
			SNew(STextBlock)
				.Text(this, &FScriptableObjectCustomization::GetDisplayTitle)
				.Font(IDetailLayoutBuilder::GetDetailFontBold())
				.ToolTipText(NodeDescription)
				.ColorAndOpacity(ScriptableObject.IsValid() ? FSlateColor::UseForeground() : FSlateColor::UseSubduedForeground())
		];

	return NameBox;
}

TSharedPtr<SHorizontalBox> FScriptableObjectCustomization::GetHeaderValueContent()
{
	return SNew(SHorizontalBox);
}

TSharedPtr<SHorizontalBox> FScriptableObjectCustomization::GetHeaderExtensionContent()
{
	TSharedPtr<SHorizontalBox> ExtensionBox = SNew(SHorizontalBox);
	UScriptableObject* ScriptableObj = ScriptableObject.Get();

	FName ClassCategory; FName PropCategory;
	ScriptableFrameworkEditor::GetScriptableCategory(GetBaseClass(), ClassCategory, PropCategory);

	// Missmatch warning
	if (ScriptableObj && IsWrapperClass(ScriptableObj->GetClass()))
	{
		ExtensionBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(0, 0, 4, 0)
			[
				SNew(SImage)
					.Image(FAppStyle::Get().GetBrush("Icons.Warning"))
					.ColorAndOpacity(FLinearColor::Yellow)
					.Visibility_Lambda([this]()
				{
					FText Dummy;
					return GetContextWarning(Dummy) ? EVisibility::Visible : EVisibility::Collapsed;
				})
					.ToolTipText_Lambda([this]()
				{
					FText Tooltip;
					GetContextWarning(Tooltip);
					return Tooltip;
				})
			];
	}

	// Picker
	if (!ScriptableObj)
	{
		ExtensionBox->AddSlot()
			.AutoWidth().VAlign(VAlign_Center)
			[
				SNew(SScriptableTypePicker)
					.HasDownArrow(false)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.ToolTipText(LOCTEXT("ChangeType", "Change Object Type"))
					.BaseClass(GetBaseClass())
					.ClassCategoryMeta(ClassCategory)
					.FilterCategoryMeta(PropCategory)
					.Filter(ScriptableFrameworkEditor::GetPropertyMetaData(PropertyHandle, PropCategory))
					.OnNodeTypePicked(SScriptableTypePicker::FOnNodeTypePicked::CreateSP(this, &FScriptableObjectCustomization::OnTypePicked))
					.Content()
					[
						SNew(SImage)
							.ColorAndOpacity(FSlateColor::UseForeground())
							.Image(FAppStyle::Get().GetBrush("Icons.PlusCircle"))
					]
			];
	}

	// Use Selected
	if (!IsWrappedByGraphNode())
	{
		ExtensionBox->AddSlot()
			.AutoWidth().VAlign(VAlign_Center)
			[
				PropertyCustomizationHelpers::MakeUseSelectedButton(FSimpleDelegate::CreateSP(this, &FScriptableObjectCustomization::OnUseSelected))
			];
	}

	// Browse / Edit
	if (ScriptableObj)
	{
		const bool bIsBlueprint = ScriptableObj->GetClass()->HasAnyClassFlags(CLASS_CompiledFromBlueprint);
		const bool bIsWrapper = IsWrapperClass(ScriptableObj->GetClass());

		if (bIsBlueprint || bIsWrapper)
		{
			FText BrowseTxt = FText::Format(LOCTEXT("Browse", "Browse to '{0}'"), NodeTitle);
			ExtensionBox->AddSlot()
				.AutoWidth().Padding(2, 0).VAlign(VAlign_Center)
				[
					PropertyCustomizationHelpers::MakeBrowseButton(FSimpleDelegate::CreateSP(this, &FScriptableObjectCustomization::OnBrowse), BrowseTxt)
				];

			FText EditTxt = FText::Format(LOCTEXT("Edit", "Edit '{0}'"), NodeTitle);
			ExtensionBox->AddSlot()
				.AutoWidth().Padding(2, 0).VAlign(VAlign_Center)
				[
					PropertyCustomizationHelpers::MakeEditButton(FSimpleDelegate::CreateSP(this, &FScriptableObjectCustomization::OnEdit), EditTxt)
				];
		}
	}

	// Options
	if (!IsWrappedByGraphNode())
	{
		ExtensionBox->AddSlot()
			.AutoWidth()
			.VAlign(VAlign_Center)
			.Padding(FMargin(4.f, 0.f, 0.f, 0.f))
			[
				SNew(SComboButton)
					.ButtonStyle(FAppStyle::Get(), "SimpleButton")
					.OnGetMenuContent(this, &FScriptableObjectCustomization::GenerateOptionsMenu)
					.ToolTipText(LOCTEXT("OptionsTooltip", "Options"))
					.HasDownArrow(false)
					.ContentPadding(FMargin(4.f, 2.f))
					.ButtonContent()
					[
						SNew(SImage)
							.Image(FAppStyle::GetBrush("Icons.ChevronDown"))
							.ColorAndOpacity(FSlateColor::UseForeground())
					]
			];
	}

	return ExtensionBox;
}

void FScriptableObjectCustomization::CustomizeChildren(TSharedRef<IPropertyHandle> InPropertyHandle, IDetailChildrenBuilder& ChildBuilder, IPropertyTypeCustomizationUtils& CustomizationUtils)
{
	PropertyUtilities = CustomizationUtils.GetPropertyUtilities();

	// Pre-fetch contexts once for optimization
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
	UScriptableObject* Obj = ScriptableObject.Get();
	if (Obj)
	{
		FScriptablePropertyUtilities::GatherAccessibleStructs(Obj, AccessibleStructs);
	}

	uint32 NumberOfChild;
	if (InPropertyHandle->GetNumChildren(NumberOfChild) == FPropertyAccess::Success)
	{
		for (uint32 Index = 0; Index < NumberOfChild; ++Index)
		{
			TSharedRef<IPropertyHandle> CategoryPropertyHandle = InPropertyHandle->GetChildHandle(Index).ToSharedRef();

			uint32 NumberOfChildrenInCategory;
			CategoryPropertyHandle->GetNumChildren(NumberOfChildrenInCategory);

			for (uint32 ChildrenInCategoryIndex = 0; ChildrenInCategoryIndex < NumberOfChildrenInCategory; ++ChildrenInCategoryIndex)
			{
				TSharedRef<IPropertyHandle> SubPropertyHandle = CategoryPropertyHandle->GetChildHandle(ChildrenInCategoryIndex).ToSharedRef();

				// We dispatch down to our recursive processor
				ProcessPropertyHandle(SubPropertyHandle, ChildBuilder, Obj, AccessibleStructs);
			}
		}
	}
}

// ------------------------------------------------------------------------------------------------
// Helpers
// ------------------------------------------------------------------------------------------------

UClass* FScriptableObjectCustomization::GetBaseClass() const
{
	// Returns the class cached at customization time (see InitCustomization). We deliberately do NOT
	// re-derive it from PropertyHandle here: deferred menus can outlive the handle's validity, and a
	// stale handle hands back a freed FProperty whose PropertyClass reads as garbage.
	return CachedBaseClass.Get();
}

bool FScriptableObjectCustomization::IsWrappedByGraphNode() const
{
	UScriptableObject* Obj = ScriptableObject.Get();
	return Obj && Obj->GetOuter() && Obj->GetOuter()->IsA<UScriptableNode>();
}

bool FScriptableObjectCustomization::IsWrapperClass(const UClass* Class) const
{
	return Class ? Class->IsChildOf(GetWrapperClass()) : false;
}

UObject* FScriptableObjectCustomization::GetInnerAsset(UScriptableObject* Obj) const
{
	if (!Obj) return nullptr;

	static const FName NAME_Asset = TEXT("Asset");
	if (FObjectProperty* AssetProp = CastField<FObjectProperty>(Obj->GetClass()->FindPropertyByName(NAME_Asset)))
	{
		if (UObject* Asset = AssetProp->GetObjectPropertyValue_InContainer(Obj))
		{
			return Asset;
		}
	}
	return nullptr;
}

// ------------------------------------------------------------------------------------------------
// Logic Implementations (Member Functions)
// ------------------------------------------------------------------------------------------------

FText FScriptableObjectCustomization::GetDisplayTitle() const
{
	if (UScriptableObject* Obj = ScriptableObject.Get())
	{
		// Attempt to retrieve a dynamic description (e.g., "Health > 50") from the object instance.
		// This allows the header to update in real-time as properties change.
		FText DynamicDesc = Obj->GetDisplayTitle();
		if (!DynamicDesc.IsEmpty())
		{
			return DynamicDesc;
		}
	}

	// Fallback: Use the static title calculated at initialization
	return NodeTitle;
}

ECheckBoxState FScriptableObjectCustomization::OnGetEnabled() const
{
	if (UScriptableObject* Obj = ScriptableObject.Get())
	{
		return Obj->IsEnabled() ? ECheckBoxState::Checked : ECheckBoxState::Unchecked;
	}
	return ECheckBoxState::Unchecked;
}

void FScriptableObjectCustomization::OnSetEnabled(ECheckBoxState NewState)
{
	if (UScriptableObject* Obj = ScriptableObject.Get())
	{
		// We manipulate the child property handle for Undo/Redo support
		if (TSharedPtr<IPropertyHandle> EnabledHandle = PropertyHandle->GetChildHandle("bEnabled"))
		{
			EnabledHandle->SetValue(NewState == ECheckBoxState::Checked);
		}
	}
}

bool FScriptableObjectCustomization::IsResetToDefaultVisible(TSharedPtr<IPropertyHandle> Handle) const
{
	UObject* Obj = nullptr;
	return Handle.IsValid() && Handle->GetValue(Obj) == FPropertyAccess::Success && Obj != nullptr;
}

void FScriptableObjectCustomization::OnResetToDefault(TSharedPtr<IPropertyHandle> Handle)
{
	UObject* Obj = nullptr;
	if (Handle->GetValue(Obj) == FPropertyAccess::Success && Obj)
	{
		// Re-instantiate the same class (reset to defaults)
		InstantiateClass(Obj->GetClass());
	}
}

FReply FScriptableObjectCustomization::OnRowMouseUp(const FGeometry& MyGeometry, const FPointerEvent& MouseEvent)
{
	if (MouseEvent.GetEffectingButton() == EKeys::RightMouseButton)
	{
		// Open the existing context menu at the mouse cursor position
		FWidgetPath WidgetPath = MouseEvent.GetEventPath() != nullptr ? *MouseEvent.GetEventPath() : FWidgetPath();

		FSlateApplication::Get().PushMenu(
			FSlateApplication::Get().GetInteractiveTopLevelWindows()[0],
			WidgetPath,
			GenerateOptionsMenu(),
			MouseEvent.GetScreenSpacePosition(),
			FPopupTransitionEffect(FPopupTransitionEffect::ContextMenu)
		);

		return FReply::Handled();
	}

	return FReply::Unhandled();
}

TSharedRef<SWidget> FScriptableObjectCustomization::GenerateOptionsMenu()
{
	FMenuBuilder MenuBuilder(/*ShouldCloseWindowAfterMenuSelection*/true, /*CommandList*/nullptr);

	UScriptableObject* ScriptableObj = ScriptableObject.Get();

	if (ScriptableObj)
	{
		MenuBuilder.BeginSection(FName("Type"), LOCTEXT("Type", "Type"));

		// Picker
		MenuBuilder.AddSubMenu(
			LOCTEXT("ReplaceWith", "Replace With"),
			LOCTEXT("ReplaceTooltip", "Replace current object with a new instance of another type"),
			FNewMenuDelegate::CreateSP(this, &FScriptableObjectCustomization::GeneratePickerMenu));

		MenuBuilder.EndSection();
	}

	MenuBuilder.BeginSection(FName("Edit"), LOCTEXT("Edit", "Edit"));

	// Copy
	MenuBuilder.AddMenuEntry(
		LOCTEXT("CopyItem", "Copy"),
		LOCTEXT("CopyItemTooltip", "Copy this item"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Copy"),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnCopyNode))
		);

	// Paste
	MenuBuilder.AddMenuEntry(
		LOCTEXT("PasteItem", "Paste"),
		LOCTEXT("PasteItemTooltip", "Paste into this item"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Paste"),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnPasteNode))
		);

	// Duplicate
	MenuBuilder.AddMenuEntry(
		LOCTEXT("DuplicateItem", "Duplicate"),
		LOCTEXT("DuplicateItemTooltip", "Duplicate this item"),
		FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Duplicate"),
		FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnDuplicateNode))
	);

	// Delete
	if (PropertyHandle->GetIndexInArray() != INDEX_NONE)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("Delete", "Remove"),
			LOCTEXT("DeleteTooltip", "Remove this item from the list"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "GenericCommands.Delete"),
			FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnDelete))
		);
	}

	// Clear
	if (ScriptableObj)
	{
		MenuBuilder.AddMenuEntry(
			LOCTEXT("Clear", "Clear"),
			LOCTEXT("ClearTooltip", "Reset this property to None"),
			FSlateIcon(FAppStyle::GetAppStyleSetName(), "Icons.X"),
			FUIAction(FExecuteAction::CreateSP(this, &FScriptableObjectCustomization::OnClear))
		);
	}

	MenuBuilder.EndSection();

	return MenuBuilder.MakeWidget();
}

void FScriptableObjectCustomization::GeneratePickerMenu(class FMenuBuilder& InMenuBuilder)
{
	UClass* BaseClass = GetBaseClass();
	if (!BaseClass) return;   // stale/invalid handle: nothing to pick

	FName ClassCategory; FName PropCategory;
	ScriptableFrameworkEditor::GetScriptableCategory(BaseClass, ClassCategory, PropCategory);

	TSharedRef<SWidget> Widget = SNew(SBox)
		.Padding(2)
		[
			SNew(SScriptableTypeSelector)
				.BaseClass(BaseClass)
				.ClassCategoryMeta(ClassCategory)
				.FilterCategoryMeta(PropCategory)
				.Filter(ScriptableFrameworkEditor::GetPropertyMetaData(PropertyHandle, PropCategory))
				.OnNodeTypePicked(SScriptableTypePicker::FOnNodeTypePicked::CreateSP(this, &FScriptableObjectCustomization::OnTypePicked))
		];

	InMenuBuilder.AddWidget(Widget, FText::GetEmpty(), true);
}

void FScriptableObjectCustomization::OnCopyNode()
{
	UObject* Obj = nullptr;
	PropertyHandle->GetValue(Obj);

	if (Obj)
	{
		FKzClipboardUtils::CopyObjectToClipboard(Obj);
	}
}

void FScriptableObjectCustomization::OnPasteNode()
{
	TArray<UObject*> OuterObjects;
	PropertyHandle->GetOuterObjects(OuterObjects);

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	ScriptableFrameworkEditor::FInstancedObjectChange Change(PropertyHandle.ToSharedRef());

	// One copy per edited object, owned by it: a single shared instance would belong to the first object only.
	TArray<UObject*> NewInstances;
	for (UObject* Outer : OuterObjects)
	{
		NewInstances.Add(Outer ? FKzClipboardUtils::PasteObjectFromClipboard<UObject>(Outer) : nullptr);
	}

	auto DiscardNewInstances = [&NewInstances]()
	{
		for (UObject* NewInstance : NewInstances)
		{
			if (NewInstance)
			{
				NewInstance->ClearFlags(RF_Transactional);
				NewInstance->MarkAsGarbage();
			}
		}
	};

	if (NewInstances.IsEmpty() || NewInstances.Contains(nullptr) || NewInstances.Num() != RawData.Num())
	{
		DiscardNewInstances();
		return;
	}

	// Type validation
	UClass* BaseClass = GetBaseClass();
	if (BaseClass && !NewInstances[0]->IsA(BaseClass))
	{
		FNotificationInfo Info(FText::Format(LOCTEXT("PasteTypeMismatch", "Cannot paste '{0}' here. Expected '{1}'."), NewInstances[0]->GetClass()->GetDisplayNameText(), BaseClass->GetDisplayNameText()));
		Info.ExpireDuration = 3.0f;
		Info.Image = FAppStyle::GetBrush("Icons.Error");
		FSlateNotificationManager::Get().AddNotification(Info);

		DiscardNewInstances();
		return;
	}

	// Notify change (vital for Undo/Redo)
	FScopedTransaction Transaction(LOCTEXT("PasteNode", "Paste Scriptable Object"));
	PropertyHandle->NotifyPreChange();

	for (int32 Index = 0; Index < NewInstances.Num(); ++Index)
	{
		// FObjectProperty stores a UObject*
		if (RawData[Index])
		{
			*static_cast<UObject**>(RawData[Index]) = NewInstances[Index];
		}
	}

	Change.Finish();
	PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

	if (PropertyUtilities)
	{
		PropertyUtilities->ForceRefresh();
	}
}

void FScriptableObjectCustomization::OnDuplicateNode() const
{
	const TSharedPtr<IPropertyHandle> ParentHandle = PropertyHandle->GetParentHandle();
	const TSharedPtr<IPropertyHandleArray> ArrayHandle = ParentHandle.IsValid() ? ParentHandle->AsArray() : nullptr;
	if (!ArrayHandle.IsValid()) return;

	TArray<void*> RawData;
	PropertyHandle->AccessRawData(RawData);

	TArray<UObject*> Originals;
	for (void* Data : RawData)
	{
		Originals.Add(Data ? *static_cast<UObject**>(Data) : nullptr);
	}

	const int32 NewIndex = PropertyHandle->GetArrayIndex() + 1;
	uint32 NumElements = 0;
	ArrayHandle->GetNumElements(NumElements);

	FScopedTransaction Transaction(LOCTEXT("DuplicateNode", "Duplicate Scriptable Object"));

	// An empty row first, then the copy: DuplicateItem names the copy of each instance on its own, and an instance with other names stops following its template.
	if (NewIndex < static_cast<int32>(NumElements))
	{
		ArrayHandle->Insert(NewIndex);
	}
	else
	{
		ArrayHandle->AddItem();
	}

	const TSharedPtr<IPropertyHandle> NewHandle = ParentHandle->GetChildHandle(NewIndex);
	if (!NewHandle.IsValid()) return;

	ScriptableFrameworkEditor::FInstancedObjectChange Change(NewHandle.ToSharedRef());
	NewHandle->NotifyPreChange();

	RawData.Reset();
	NewHandle->AccessRawData(RawData);
	for (int32 Index = 0; Index < RawData.Num(); ++Index)
	{
		// With several objects edited, Insert adds the row only to the first one.
		UObject** Value = static_cast<UObject**>(RawData[Index]);
		if (Value && !*Value && Originals.IsValidIndex(Index) && Originals[Index])
		{
			TGuardValue<bool> NewIDs(UScriptableObject::bNewIDsOnDuplicate, true);
			*Value = DuplicateObject<UObject>(Originals[Index], Originals[Index]->GetOuter());
		}
	}

	Change.Finish();
	NewHandle->NotifyPostChange(EPropertyChangeType::ValueSet);
	NewHandle->NotifyFinishedChangingProperties();
}

void FScriptableObjectCustomization::OnDelete()
{
	if (PropertyHandle.IsValid())
	{
		TSharedPtr<IPropertyHandle> ParentHandle = PropertyHandle->GetParentHandle();
		if (ParentHandle.IsValid() && ParentHandle->AsArray().IsValid())
		{
			ParentHandle->AsArray()->DeleteItem(PropertyHandle->GetIndexInArray());
		}
	}
}

void FScriptableObjectCustomization::OnClear()
{
	static const FString None("None");
	PropertyHandle->SetValueFromFormattedString(None);
}

void FScriptableObjectCustomization::OnBrowse()
{
	if (UScriptableObject* Obj = ScriptableObject.Get())
	{
		UObject* Target = Obj->GetClass()->ClassGeneratedBy; // Default: Blueprint

		if (IsWrapperClass(Obj->GetClass()))
		{
			if (UObject* Inner = GetInnerAsset(Obj))
			{
				Target = Inner;
			}
		}

		if (Target)
		{
			TArray<FAssetData> SyncAssets = { FAssetData(Target) };
			GEditor->SyncBrowserToObjects(SyncAssets);
		}
	}
}

void FScriptableObjectCustomization::OnEdit()
{
	if (UScriptableObject* Obj = ScriptableObject.Get())
	{
		UObject* Target = Obj->GetClass()->ClassGeneratedBy; // Default: Blueprint

		if (IsWrapperClass(Obj->GetClass()))
		{
			if (UObject* Inner = GetInnerAsset(Obj))
			{
				Target = Inner;
			}
		}

		if (Target)
		{
			GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->OpenEditorForAsset(Target);
		}
	}
}

void FScriptableObjectCustomization::OnUseSelected()
{
	TArray<FAssetData> SelectedAssets;
	GEditor->GetContentBrowserSelections(SelectedAssets);

	for (const FAssetData& AssetData : SelectedAssets)
	{
		// 1. Check for Blueprint Class
		if (UBlueprint* SelectedBlueprint = Cast<UBlueprint>(AssetData.GetAsset()))
		{
			if (SelectedBlueprint->GeneratedClass && SelectedBlueprint->GeneratedClass->IsChildOf(GetBaseClass()))
			{
				InstantiateClass(SelectedBlueprint->GeneratedClass);
				return;
			}
		}
		// 2. Check for Task/Condition Asset (Wrappers)
		if (AssetData.IsInstanceOf<UScriptableObjectAsset>())
		{
			OnAssetPicked(AssetData);
			return;
		}
	}
}

bool FScriptableObjectCustomization::GetContextWarning(FText& OutTooltip) const
{
	UScriptableObject* Wrapper = ScriptableObject.Get();
	if (!Wrapper) return false;

	// Get the Inner Asset
	UScriptableObjectAsset* InnerAsset = Cast<UScriptableObjectAsset>(GetInnerAsset(Wrapper));
	if (!InnerAsset) return false;

	// If the asset doesn't require anything, everything is OK.
	const FInstancedPropertyBag* RequiredContext = InnerAsset->GetContext();
	if (!RequiredContext || RequiredContext->GetNumPropertiesInBag() == 0) return false;

	// Get Available Contexts (Outer Scope)
	TArray<FPropertyBindingBindableStructDescriptor> AvailableContexts;
	FScriptablePropertyUtilities::GatherAccessibleStructs(Wrapper, AvailableContexts);

	TArray<FString> MissingParams;

	// Iterate Requirements
	const UPropertyBag* BagStruct = RequiredContext->GetPropertyBagStruct();
	for (TFieldIterator<FProperty> It(BagStruct); It; ++It)
	{
		const FProperty* ReqProp = *It;
		const FName ReqName = ReqProp->GetFName();
		bool bFound = false;

		// Search in all available bags (Global Context, Local Variables, etc.)
		for (const FPropertyBindingBindableStructDescriptor& ContextDesc : AvailableContexts)
		{
			if (const UStruct* Struct = ContextDesc.Struct.Get())
			{
				if (const FProperty* SourceProp = Struct->FindPropertyByName(ReqName))
				{
					// Found a variable with the same name.
					// Now check for type compatibility.
					if (FScriptablePropertyUtilities::ArePropertiesCompatible(SourceProp, ReqProp))
					{
						bFound = true;
						break;
					}
				}
			}
		}

		if (!bFound)
		{
			MissingParams.Add(ReqName.ToString());
		}
	}

	if (MissingParams.Num() > 0)
	{
		FString MissingStr = FString::Join(MissingParams, TEXT(", "));
		OutTooltip = FText::Format(LOCTEXT("ContextWarning", "Missing Context Parameters.\nThe asset expects these variables, but they are not found in the current context:\n- {0}"), FText::FromString(MissingStr));
		return true;
	}

	return false;
}

void FScriptableObjectCustomization::OnTypePicked(const UStruct* InStruct, const FAssetData& AssetData)
{
	if (AssetData.IsValid())
	{
		OnAssetPicked(AssetData);
	}
	else if (const UClass* PickedClass = Cast<UClass>(InStruct))
	{
		InstantiateClass(PickedClass);
	}
}

void FScriptableObjectCustomization::OnAssetPicked(const FAssetData& AssetData)
{
	if (AssetData.IsInstanceOf(UScriptableObjectAsset::StaticClass()))
	{
		UClass* WrapperClass = GetWrapperClass();
		if (WrapperClass)
		{
			InstantiateClass(WrapperClass, [&]()
			{
				ScriptableFrameworkEditor::SetWrapperAssetProperty(PropertyHandle, AssetData.GetAsset());
			});
		}
	}
}

void FScriptableObjectCustomization::InstantiateClass(const UClass* NewClass, TFunction<void()> OnInstanceCreated)
{
	if (NewClass->IsChildOf(GetBaseClass()))
	{
		FScopedTransaction Transaction(LOCTEXT("InstantiateClass", "Instantiate Class"));
		ScriptableFrameworkEditor::FInstancedObjectChange Change(PropertyHandle.ToSharedRef());
		PropertyHandle->NotifyPreChange();

		// An interactive change never closes the transaction it opens.
		PropertyCustomizationHelpers::CreateNewInstanceOfEditInlineObjectClass(
			PropertyHandle.ToSharedRef(),
			const_cast<UClass*>(NewClass),
			EPropertyValueSetFlags::InteractiveChange | EPropertyValueSetFlags::NotTransactable
		);

		if (OnInstanceCreated)
		{
			OnInstanceCreated();
		}

		Change.Finish();
		PropertyHandle->NotifyPostChange(EPropertyChangeType::ValueSet);

		if (PropertyUtilities) PropertyUtilities->ForceRefresh();
	}
}

// ------------------------------------------------------------------------------------------------
// General Binding & Children Logic
// ------------------------------------------------------------------------------------------------

void FScriptableObjectCustomization::GenerateArrayElement(TSharedRef<IPropertyHandle> ChildHandle, int32 ArrayIndex, IDetailChildrenBuilder& ChildrenBuilder)
{
	if (UScriptableObject* Obj = ScriptableObject.Get())
	{
		if (ScriptableFrameworkEditor::IsPropertyExtendable(ChildHandle))
		{
			TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
			FScriptablePropertyUtilities::GatherAccessibleStructs(Obj, AccessibleStructs);
			ProcessPropertyHandle(ChildHandle, ChildrenBuilder, Obj, AccessibleStructs);
			return;
		}
	}
	ChildrenBuilder.AddProperty(ChildHandle);
}

void FScriptableObjectCustomization::BindPropertyRow(IDetailPropertyRow& Row, TSharedRef<IPropertyHandle> Handle, UScriptableObject* Obj)
{
	// 1. Fetch available variables (Need Action Handle for this to find Context)
	TArray<FPropertyBindingBindableStructDescriptor> AccessibleStructs;
	FScriptablePropertyUtilities::GatherAccessibleStructs(Obj, AccessibleStructs);

	// 2. Paths
	FPropertyBindingPath TargetPath;
	ScriptableFrameworkEditor::MakeStructPropertyPathFromPropertyHandle(Obj, Handle, TargetPath);

	TSharedPtr<ScriptableBindingUI::FCachedBindingData> CachedData =
		MakeShared<ScriptableBindingUI::FCachedBindingData>(Obj, TargetPath, Handle, Handle, AccessibleStructs, GetPropertyUtilities());

	ScriptableBindingUI::ModifyRow(Obj, Row, CachedData);
}

#undef LOCTEXT_NAMESPACE