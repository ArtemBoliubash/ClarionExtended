// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonWidgetViewText.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonWidgetBPEditToolBase_Internal.h"
#include "ClaireonNameResolver.h"
#include "ClaireonWidgetHelpers.h"
#include "Bindings/MVVMConversionFunctionHelper.h"
#include "Components/Widget.h"
#include "EdGraph/EdGraphPin.h"
#include "EdGraphSchema_K2.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "MVVMBlueprintPin.h"
#include "MVVMBlueprintView.h"
#include "MVVMBlueprintViewBinding.h"
#include "MVVMBlueprintViewConversionFunction.h"
#include "MVVMPropertyPath.h"
#include "MVVMViewModelBase.h"
#include "View/MVVMViewModelContextResolver.h"
#include "WidgetBlueprint.h"

FClaireonWidgetViewText::FClaireonWidgetViewText(UWidgetBlueprint* InBlueprint, bool bInCheck)
	: Blueprint(InBlueprint)
	, bCheck(bInCheck)
{
	if (const UMVVMBlueprintView* View = ClaireonWidgetHelpers::GetMVVMBlueprintView(Blueprint))
	{
		for (const FMVVMBlueprintViewModelContext& Model : View->GetViewModels())
		{
			Models.Add(Model.GetViewModelName(), Model);
		}
	}
}

UMVVMBlueprintView* FClaireonWidgetViewText::EditView() const
{
	UMVVMBlueprintView* View = ClaireonWidgetHelpers::GetOrCreateMVVMBlueprintView(Blueprint);
	View->SetFlags(RF_Transactional);
	View->Modify();
	return View;
}

FString FClaireonWidgetViewText::WriteModels() const
{
	FString Out;
	for (const TPair<FName, FMVVMBlueprintViewModelContext>& Model : Models)
	{
		const UClass* Class = Model.Value.GetViewModelClass();
		if (!Class)
		{
			Out += FString::Printf(TEXT("# view model '%s' has lost its class\n"), *Model.Key.ToString());
			continue;
		}
		Out += FString::Printf(TEXT("%s #%s\n"), Class->IsNative() ? *Class->GetName() : *Class->GetPackage()->GetName(), *Model.Key.ToString());
		Out += FClaireonPropertyText::WriteStruct(FMVVMBlueprintViewModelContext::StaticStruct(), &Model.Value, Blueprint, TEXT("  "),
			{ TEXT("ViewModelContextId"), TEXT("NotifyFieldValueClass"), TEXT("ViewModelName"), TEXT("Resolver"), TEXT("InstancedViewModel") });
		if (Model.Value.Resolver)
		{
			Out += FString::Printf(TEXT("  # resolver %s\n"), *Model.Value.Resolver->GetClass()->GetName());
		}
	}
	return Out;
}

FString FClaireonWidgetViewText::WritePath(const FMVVMBlueprintPropertyPath& Path) const
{
	FString Owner = TEXT("self");
	if (Path.GetSource(Blueprint) == EMVVMBlueprintFieldPathSource::ViewModel)
	{
		Owner = TEXT("?");
		for (const TPair<FName, FMVVMBlueprintViewModelContext>& Model : Models)
		{
			Owner = Model.Value.GetViewModelId() == Path.GetViewModelId() ? Model.Key.ToString() : Owner;
		}
	}
	else if (Path.GetSource(Blueprint) == EMVVMBlueprintFieldPathSource::Widget)
	{
		Owner = TEXT("#") + Path.GetWidgetName().ToString();
	}
	const FString Fields = Path.GetPropertyPath(Blueprint->SkeletonGeneratedClass);
	return Fields.IsEmpty() ? Owner : Owner + TEXT(".") + Fields;
}

FString FClaireonWidgetViewText::WriteSource(const FMVVMBlueprintViewBinding& Binding) const
{
	FString Out = WritePath(Binding.SourcePath);
	UMVVMBlueprintViewConversionFunction* Conversion = Binding.Conversion.SourceToDestinationConversion;
	if (const UFunction* Function = Conversion ? Conversion->GetConversionFunction().GetFunction(Blueprint) : nullptr)
	{
		TArray<FString> Arguments;
		for (const FMVVMBlueprintPin& Pin : Conversion->GetPins())
		{
			const FString Value = Pin.UsedPathAsValue() ? WritePath(Pin.GetPath()) : Pin.GetValueAsString(Blueprint->SkeletonGeneratedClass);
			const FProperty* Parameter = Function->FindPropertyByName(Pin.GetId().GetNames().IsEmpty() ? NAME_None : Pin.GetId().GetNames()[0]);
			FString Default;
			UEdGraphSchema_K2::FindFunctionParameterDefaultValue(Function, Parameter, Default);
			if (Parameter && !Pin.IsSplit() && !Value.IsEmpty() && (Pin.UsedPathAsValue() || Value != Default))
			{
				Arguments.Add(FString::JoinBy(Pin.GetId().GetNames(), TEXT("."), [](const FName Name) { return Name.ToString(); }) + TEXT("=") + Value);
			}
		}
		const bool bOwn = Blueprint->SkeletonGeneratedClass && Blueprint->SkeletonGeneratedClass->IsChildOf(Function->GetOwnerClass());
		Out = (bOwn ? FString() : Function->GetOwnerClass()->GetName() + TEXT(".")) + Function->GetName() + TEXT("(") + FString::Join(Arguments, TEXT(", ")) + TEXT(")");
	}
	if (Binding.BindingType != EMVVMBindingMode::OneWayToDestination)
	{
		Out += TEXT(", ") + StaticEnum<EMVVMBindingMode>()->GetNameStringByValue(static_cast<int64>(Binding.BindingType));
	}
	return Out + (Binding.bEnabled ? TEXT("") : TEXT(", disabled"));
}

FString FClaireonWidgetViewText::WriteBindings(const UWidget* Widget, const FString& Indent) const
{
	FString Out;
	const UMVVMBlueprintView* View = ClaireonWidgetHelpers::GetMVVMBlueprintView(Blueprint);
	for (const FMVVMBlueprintViewBinding& Binding : View ? View->GetBindings() : TArrayView<const FMVVMBlueprintViewBinding>())
	{
		if (Binding.DestinationPath.GetWidgetName() == Widget->GetFName())
		{
			Out += Indent + Binding.DestinationPath.GetPropertyPath(Blueprint->SkeletonGeneratedClass) + TEXT(" <- ") + WriteSource(Binding) + TEXT("\n");
			Out += Binding.Conversion.DestinationToSourceConversion ? Indent + TEXT("# has a conversion back to the source\n") : FString();
		}
	}
	return Out;
}

UClass* FClaireonWidgetViewText::FindModelClass(const FString& Name)
{
	UClass* Class = nullptr;
	if (Name.StartsWith(TEXT("/")))
	{
		const FString Path = Name.Contains(TEXT(".")) ? Name : Name + TEXT(".") + FPackageName::GetShortName(Name) + TEXT("_C");
		Class = LoadObject<UClass>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	}
	else
	{
		Class = FindFirstObject<UClass>(*Name, EFindFirstObjectOptions::NativeFirst);
	}
	// The context takes only classes that tell about changed fields
	const bool bModel = Class && !Class->IsChildOf<UWidget>() && FMVVMBlueprintViewModelContext(Class, NAME_None).GetViewModelId().IsValid();
	return bModel ? Class : nullptr;
}

bool FClaireonWidgetViewText::AddModel(const UClass* Class, const FString& Name, FString& OutError)
{
	if (FindFProperty<FProperty>(Blueprint->SkeletonGeneratedClass, FName(*Name)) || HasModel(Name))
	{
		OutError = FString::Printf(TEXT("the name '%s' is taken"), *Name);
		return false;
	}
	FMVVMBlueprintViewModelContext Model(Class, FName(*Name));
	// The text leaves out the default
	const EMVVMBlueprintViewModelContextCreationType Default = FMVVMBlueprintViewModelContext().CreationType;
	Model.CreationType = UE::MVVM::GetAllowedContextCreationType(Class).Contains(Default) ? Default : Model.CreationType;
	if (!Model.GetViewModelId().IsValid() || Class->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("'%s' cannot be used as a view model"), *Class->GetName());
		return false;
	}
	Models.Add(FName(*Name), Model);
	if (!bCheck)
	{
		EditView()->AddViewModel(Model);
	}
	return true;
}

bool FClaireonWidgetViewText::SetModel(const FString& Name, const FString& Line, FString& OutError)
{
	FMVVMBlueprintViewModelContext& Model = Models.FindChecked(FName(*Name));
	FString Key;
	FString Value;
	Line.Split(TEXT("="), &Key, &Value);
	const FProperty* Property = FindFProperty<FProperty>(FMVVMBlueprintViewModelContext::StaticStruct(), FName(*Key.TrimStartAndEnd()));
	const bool bSetting = Property && Property->HasAnyPropertyFlags(CPF_Edit) && !Property->IsA<FObjectPropertyBase>() && Property->GetFName() != TEXT("ViewModelName");
	if (!bSetting)
	{
		OutError = FString::Printf(TEXT("a view model has no setting '%s'"), *Key.TrimStartAndEnd());
		return false;
	}
	if (!Property->ImportText_Direct(*Value.TrimStartAndEnd(), Property->ContainerPtrToValuePtr<void>(&Model), Blueprint, PPF_None))
	{
		OutError = FString::Printf(TEXT("'%s' cannot be set to '%s'"), *Key.TrimStartAndEnd(), *Value.TrimStartAndEnd());
		return false;
	}
	if (!bCheck)
	{
		*EditView()->FindViewModel(Model.GetViewModelId()) = Model;
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	}
	return true;
}

void FClaireonWidgetViewText::RemoveModel(const FString& Name)
{
	const FMVVMBlueprintViewModelContext Model = Models.FindAndRemoveChecked(FName(*Name));
	if (bCheck)
	{
		return;
	}
	UMVVMBlueprintView* View = EditView();
	for (int32 Index = View->GetNumBindings() - 1; Index >= 0; --Index)
	{
		const FMVVMBlueprintViewBinding& Binding = *View->GetBindingAt(Index);
		const UMVVMBlueprintViewConversionFunction* Conversion = Binding.Conversion.SourceToDestinationConversion;
		const bool bReads = Binding.SourcePath.GetViewModelId() == Model.GetViewModelId()
			|| (Conversion && Conversion->GetPins().ContainsByPredicate([&Model](const FMVVMBlueprintPin& Pin) { return Pin.UsedPathAsValue() && Pin.GetPath().GetViewModelId() == Model.GetViewModelId(); }));
		if (bReads)
		{
			View->RemoveBindingAt(Index);
		}
	}
	View->RemoveViewModel(Model.GetViewModelId());
}

bool FClaireonWidgetViewText::IsSource(const FString& Source) const
{
	FString Owner = Source;
	Source.Split(TEXT("."), &Owner, nullptr);
	return Source.Contains(TEXT("(")) || Source.StartsWith(TEXT("#")) || HasModel(Owner.TrimStartAndEnd());
}

bool FClaireonWidgetViewText::ResolveFields(const UClass* Class, const FString& Text, FMVVMBlueprintPropertyPath& Path, FString& OutError) const
{
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT("."));
	const UStruct* Owner = Class;
	Path.ResetPropertyPath();
	for (const FString& Part : Parts)
	{
		const UClass* OwnerClass = Cast<UClass>(Owner);
		const FProperty* Property = Owner ? FindFProperty<FProperty>(Owner, FName(*Part)) : nullptr;
		const UFunction* Function = !Property && OwnerClass ? OwnerClass->FindFunctionByName(FName(*Part)) : nullptr;
		if (!Property && !Function)
		{
			OutError = FString::Printf(TEXT("'%s' has no property or function '%s'"), Owner ? *Owner->GetName() : *Text, *Part);
			return false;
		}
		Path.AppendPropertyPath(Blueprint, Property ? UE::MVVM::FMVVMConstFieldVariant(Property) : UE::MVVM::FMVVMConstFieldVariant(Function));
		const FProperty* Value = Property ? Property : Function->GetReturnProperty();
		const FStructProperty* Struct = CastField<FStructProperty>(Value);
		const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Value);
		Owner = Struct ? static_cast<const UStruct*>(Struct->Struct) : Object ? Object->PropertyClass.Get() : nullptr;
	}
	OutError = TEXT("a path needs a property, as in 'Model.Property'");
	return !Parts.IsEmpty();
}

bool FClaireonWidgetViewText::ParsePath(const FString& Text, const TFunctionRef<UWidget*(const FString&)>& FindWidget, FMVVMBlueprintPropertyPath& Path, FString& OutError) const
{
	FString Owner = Text;
	FString Fields;
	Text.Split(TEXT("."), &Owner, &Fields);
	if (const FMVVMBlueprintViewModelContext* Model = Models.Find(FName(*Owner)))
	{
		Path.SetViewModelId(Model->GetViewModelId());
		return ResolveFields(Model->GetViewModelClass(), Fields, Path, OutError);
	}
	if (Owner == TEXT("self"))
	{
		Path.SetSelfContext();
		return ResolveFields(Blueprint->SkeletonGeneratedClass, Fields, Path, OutError);
	}
	const UWidget* Widget = Owner.StartsWith(TEXT("#")) ? FindWidget(Owner.Mid(1)) : nullptr;
	if (!Widget)
	{
		OutError = FString::Printf(TEXT("'%s' is no view model, widget '#Name' or 'self'"), *Owner);
		return false;
	}
	Path.SetWidgetName(Widget->GetFName());
	return ResolveFields(Widget->GetClass(), Fields, Path, OutError);
}

TArray<FString> FClaireonWidgetViewText::SplitArguments(const FString& Text)
{
	TArray<FString> Out;
	int32 Depth = 0;
	bool bQuoted = false;
	FString Part;
	for (const TCHAR C : Text)
	{
		bQuoted = C == TEXT('"') ? !bQuoted : bQuoted;
		Depth += bQuoted ? 0 : C == TEXT('(') ? 1 : C == TEXT(')') ? -1 : 0;
		if (C == TEXT(',') && Depth == 0 && !bQuoted)
		{
			Out.Add(Part.TrimStartAndEnd());
			Part.Reset();
			continue;
		}
		Part += C;
	}
	Out.Add(Part.TrimStartAndEnd());
	return Out;
}

bool FClaireonWidgetViewText::Unbind(const UWidget* Widget, const FString& Property)
{
	const UMVVMBlueprintView* View = ClaireonWidgetHelpers::GetMVVMBlueprintView(Blueprint);
	bool bFound = false;
	for (int32 Index = View ? View->GetNumBindings() - 1 : INDEX_NONE; Index >= 0; --Index)
	{
		const FMVVMBlueprintViewBinding& Binding = *View->GetBindingAt(Index);
		if (Binding.DestinationPath.GetWidgetName() == Widget->GetFName() && !Fresh.Contains(Binding.BindingId)
			&& (Property.IsEmpty() || Binding.DestinationPath.GetPropertyPath(Blueprint->SkeletonGeneratedClass) == Property))
		{
			bFound = true;
			if (!bCheck)
			{
				EditView()->RemoveBindingAt(Index);
			}
		}
	}
	return bFound;
}

bool FClaireonWidgetViewText::Bind(const UWidget* Widget, const FString& Property, const FString& Source, const TFunctionRef<UWidget*(const FString&)>& FindWidget, FString& OutError)
{
	if (WriteBindings(Widget, FString()).Contains(Property + TEXT(" <- ") + Source + TEXT("\n"), ESearchCase::CaseSensitive))
	{
		return true;
	}
	FMVVMBlueprintViewBinding Binding;
	Binding.DestinationPath.SetWidgetName(Widget->GetFName());
	if (!ResolveFields(Widget->GetClass(), Property, Binding.DestinationPath, OutError))
	{
		return false;
	}
	// 'Path' or 'Function(Pin=Path)', then the mode and 'disabled'
	const TArray<FString> Parts = SplitArguments(Source);
	for (int32 Index = 1; Index < Parts.Num(); ++Index)
	{
		const bool bDisabled = Parts[Index] == TEXT("disabled");
		Binding.bEnabled = Binding.bEnabled && !bDisabled;
		if (!bDisabled && !ClaireonWidgetBPInternal::ParseBindingMode(Parts[Index], Binding.BindingType))
		{
			OutError = FString::Printf(TEXT("'%s' is no binding mode: OneWayToDestination, OneWayToSource, TwoWay, OneTimeToDestination, OneTimeToSource or disabled"), *Parts[Index]);
			return false;
		}
	}
	FString FunctionName;
	FString Arguments;
	const UFunction* Function = nullptr;
	struct FArgument
	{
		TArray<FName> Names;
		FMVVMBlueprintPropertyPath Path;
		FString Value;
	};
	TArray<FArgument> Values;
	if (Parts[0].Split(TEXT("("), &FunctionName, &Arguments))
	{
		Arguments.RemoveFromEnd(TEXT(")"));
		Function = ClaireonWidgetBPInternal::ResolveConversionFunction(Blueprint, FunctionName.TrimStartAndEnd().Replace(TEXT("."), TEXT("::")), OutError);
		if (!Function)
		{
			return false;
		}
		TArray<FName> Inputs;
		for (TFieldIterator<FProperty> It(Function); It; ++It)
		{
			if (It->HasAnyPropertyFlags(CPF_Parm) && !It->HasAnyPropertyFlags(CPF_ReturnParm) && (!It->HasAnyPropertyFlags(CPF_OutParm) || It->HasAnyPropertyFlags(CPF_ReferenceParm)))
			{
				Inputs.Add(It->GetFName());
			}
		}
		for (const FString& Each : SplitArguments(Arguments))
		{
			FString Name;
			FString Value = Each;
			FArgument& Argument = Values.AddDefaulted_GetRef();
			// Without a name the arguments are in order
			if (Each.Split(TEXT("="), &Name, &Value))
			{
				TArray<FString> Names;
				Name.ParseIntoArray(Names, TEXT("."));
				for (const FString& Part : Names)
				{
					Argument.Names.Add(FName(*Part.TrimStartAndEnd()));
				}
			}
			else if (Inputs.IsValidIndex(Values.Num() - 1))
			{
				Argument.Names.Add(Inputs[Values.Num() - 1]);
			}
			if (Argument.Names.IsEmpty() || !Inputs.Contains(Argument.Names[0]))
			{
				OutError = FString::Printf(TEXT("'%s' has no input for '%s', it takes: %s"), *Function->GetName(), *Each, *FString::JoinBy(Inputs, TEXT(", "), [](const FName Input) { return Input.ToString(); }));
				return false;
			}
			Argument.Value = Value.TrimStartAndEnd();
			if (IsSource(Argument.Value) || Argument.Value.StartsWith(TEXT("self.")))
			{
				if (!ParsePath(Argument.Value, FindWidget, Argument.Path, OutError))
				{
					return false;
				}
				Argument.Value.Reset();
			}
		}
	}
	else if (!ParsePath(Parts[0], FindWidget, Binding.SourcePath, OutError))
	{
		return false;
	}
	if (bCheck)
	{
		return true;
	}

	Unbind(Widget, Property);
	FMVVMBlueprintViewBinding& Added = EditView()->AddDefaultBinding();
	Fresh.Add(Added.BindingId);
	Binding.BindingId = Added.BindingId;
	Added = Binding;
	if (Function)
	{
		UMVVMBlueprintViewConversionFunction* Conversion = NewObject<UMVVMBlueprintViewConversionFunction>(Blueprint, NAME_None, RF_Transactional);
		Added.Conversion.SourceToDestinationConversion = Conversion;
		Conversion->SetDestinationPath(Added.DestinationPath);
		Conversion->InitializeFromFunction(Blueprint, UE::MVVM::ConversionFunctionHelper::CreateWrapperName(Added, true), Function);
		for (const FArgument& Argument : Values)
		{
			const FMVVMBlueprintPinId Id(Argument.Names);
			UEdGraphPin* Pin = Argument.Path.IsValid() ? nullptr : Conversion->GetOrCreateGraphPin(Blueprint, Id);
			if (Pin)
			{
				Pin->GetSchema()->TrySetDefaultValue(*Pin, Argument.Value);
				Conversion->SavePinValues(Blueprint);
			}
			else if (Argument.Path.IsValid())
			{
				Conversion->SetGraphPin(Blueprint, Id, Argument.Path);
			}
		}
	}
	FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
	return true;
}
