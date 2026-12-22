// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMaterialScript.h"
#include "Tools/ClaireonMaterialInstanceScript.h"
#include "Materials/MaterialExpressionMaterialAttributeLayers.h"
#include "Tools/ClaireonMaterialHelpers.h"
#include "Tools/ClaireonPropertyUtils.h"

#include "MaterialEditingLibrary.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpression.h"
#include "Materials/MaterialAttributeDefinitionMap.h"
#include "Materials/MaterialExpressionComment.h"
#include "Materials/MaterialExpressionComponentMask.h"
#include "Materials/MaterialExpressionGetMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionSetMaterialAttributes.h"
#include "Materials/MaterialExpressionStaticComponentMaskParameter.h"
#include "Materials/MaterialExpressionTextureBase.h"
#include "Materials/MaterialExpressionTransformPosition.h"
#include "Materials/MaterialFunction.h"
#include "Misc/ScopeExit.h"
#include "UObject/UObjectHash.h"

FClaireonMaterialScript::FClaireonMaterialScript(UObject* Asset)
	: Owner(Asset)
	, Material(Cast<UMaterial>(Asset))
	, Function(Cast<UMaterialFunction>(Asset))
{
}

UObject* FClaireonMaterialScript::MakeCopy(UObject* Asset)
{
	// PostLoad would compile the shaders of the copy
	TMap<UObject*, UObject*> Created;
	FObjectDuplicationParameters Parameters = InitStaticDuplicateObjectParams(Asset, GetTransientPackage());
	Parameters.bSkipPostLoad = true;
	Parameters.CreatedObjects = &Created;
	UObject* Copy = StaticDuplicateObjectEx(Parameters);
	Copy->ClearFlags(RF_AllFlags & (RF_Public | RF_Standalone));
	for (const TPair<UObject*, UObject*>& Pair : Created)
	{
		Pair.Value->ClearFlags(RF_NeedPostLoad | RF_NeedPostLoadSubobjects);
	}
	if (UMaterial* Material = Cast<UMaterial>(Copy))
	{
		Material->bIsPreviewMaterial = true;
	}
	return Copy;
}

FMaterialExpressionCollection& FClaireonMaterialScript::Collection() const
{
	return Material ? Material->GetExpressionCollection() : Function->GetExpressionCollection();
}

FString FClaireonMaterialScript::Id(const UObject* Expression)
{
	FString Name = Expression->GetName();
	Name.RemoveFromStart(TEXT("MaterialExpression"));
	return Name;
}

UMaterialExpression* FClaireonMaterialScript::Find(const FString& Name) const
{
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		if (Expression && (Id(Expression) == Name || Expression->GetName() == Name))
		{
			return Expression;
		}
	}
	for (UMaterialExpressionComment* Comment : Collection().EditorComments)
	{
		if (Comment && (Id(Comment) == Name || Comment->GetName() == Name))
		{
			return Comment;
		}
	}
	return nullptr;
}

TArray<UMaterialExpression*> FClaireonMaterialScript::NodesIn(const UMaterialExpressionComment* Comment) const
{
	const FIntPoint At(Comment->MaterialExpressionEditorX, Comment->MaterialExpressionEditorY);
	const FIntRect Box(At, At + FIntPoint(Comment->SizeX, Comment->SizeY));
	TArray<UMaterialExpression*> Out;
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		if (Expression && Box.Contains(FIntPoint(Expression->MaterialExpressionEditorX, Expression->MaterialExpressionEditorY)))
		{
			Out.Add(Expression);
		}
	}
	return Out;
}

bool FClaireonMaterialScript::SetNodes(UMaterialExpressionComment* Comment, const FString& Names, FString& OutError)
{
	TArray<FString> Parts;
	Names.ParseIntoArray(Parts, TEXT(","));
	TArray<UMaterialExpression*> Nodes;
	for (FString Part : Parts)
	{
		Part.TrimStartAndEndInline();
		Part.RemoveFromStart(TEXT("#"));
		UMaterialExpression* Node = Find(Part);
		if (!Node || Node->IsA<UMaterialExpressionComment>())
		{
			OutError = FString::Printf(TEXT("node reference '#%s' not found, 'Nodes' takes expressions of the graph"), *Part);
			return false;
		}
		Nodes.AddUnique(Node);
	}
	TArray<UMaterialExpression*> Old = NodesIn(Comment);
	const bool bSame = Old.Num() == Nodes.Num() && !Old.ContainsByPredicate([&Nodes](UMaterialExpression* Each) { return !Nodes.Contains(Each); });
	if (!bSame && !Nodes.IsEmpty())
	{
		Boxes.Add(Comment, Nodes);
	}
	return true;
}

TArray<FClaireonMaterialScript::FInputPin> FClaireonMaterialScript::Inputs(UMaterialExpression* Expression) const
{
	TArray<FInputPin> Out;
	const UEnum* Properties = StaticEnum<EMaterialProperty>();
	for (int32 Index = 0; !Expression && Material && Index < MP_MAX; ++Index)
	{
		if (FExpressionInput* Input = Material->GetExpressionInputForProperty(static_cast<EMaterialProperty>(Index)))
		{
			Out.Add({ Input, Properties->GetNameStringByValue(Index).Replace(TEXT("MP_"), TEXT("")) });
		}
	}
	const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression);
	const TArray<FGuid>* Attributes = Cast<UMaterialExpressionSetMaterialAttributes>(Expression) ? AttributesOf(Expression) : nullptr;
	for (int32 Index = 0; Expression && Expression->GetInput(Index); ++Index)
	{
		if (Attributes && Attributes->IsValidIndex(Index - 1))
		{
			Out.Add({ Expression->GetInput(Index), FMaterialAttributeDefinitionMap::GetAttributeName((*Attributes)[Index - 1]) });
			continue;
		}
		const FName Name = Call ? Call->GetInputNameWithType(Index, false) : Expression->GetInputName(Index);
		Out.Add({ Expression->GetInput(Index), Name.IsNone() ? FString(TEXT("Input")) : Name.ToString() });
	}
	return Out;
}

FString FClaireonMaterialScript::OutputName(UMaterialExpression* Expression, int32 Index)
{
	const TArray<FExpressionOutput>& Outputs = Expression->GetOutputs();
	const TArray<FGuid>* Attributes = AttributesOf(Expression);
	const auto Name = [&Outputs, Attributes](int32 At)
	{
		if (Attributes && Attributes->IsValidIndex(At - 1))
		{
			return FMaterialAttributeDefinitionMap::GetAttributeName((*Attributes)[At - 1]);
		}
		const FExpressionOutput& Output = Outputs[At];
		if (!Output.OutputName.IsNone())
		{
			return Output.OutputName.ToString();
		}
		return FString(Output.MaskR ? TEXT("R") : TEXT("")) + (Output.MaskG ? TEXT("G") : TEXT("")) + (Output.MaskB ? TEXT("B") : TEXT("")) + (Output.MaskA ? TEXT("A") : TEXT(""));
	};
	const FString Wanted = Outputs.IsValidIndex(Index) ? Name(Index) : FString();
	for (int32 Other = 0; Other < Outputs.Num(); ++Other)
	{
		if (Wanted.IsEmpty() || (Other != Index && Name(Other) == Wanted))
		{
			return FString::FromInt(Index);
		}
	}
	return Wanted;
}

FString FClaireonMaterialScript::Write() const
{
	FString Out = Values(Owner, FString());
	WriteLinks(nullptr, FString(), Out);

	// From the outputs to the sources, the way a material is read
	TArray<UMaterialExpression*> Order;
	const auto Visit = [&](auto& Self, UMaterialExpression* Expression) -> void
	{
		if (!Expression || Order.Contains(Expression))
		{
			return;
		}
		Order.Add(Expression);
		for (const FInputPin& Pin : Inputs(Expression))
		{
			Self(Self, Pin.Input->Expression);
		}
		if (const UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression))
		{
			Self(Self, Usage->Declaration);
		}
	};
	for (const FInputPin& Pin : Inputs(nullptr))
	{
		Visit(Visit, Pin.Input->Expression);
	}
	TSet<UMaterialExpression*> Used;
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		for (const FInputPin& Pin : Expression ? Inputs(Expression) : TArray<FInputPin>())
		{
			Used.Add(Pin.Input->Expression);
		}
	}
	for (const bool bEnds : { true, false })
	{
		for (UMaterialExpression* Expression : Collection().Expressions)
		{
			if (!bEnds || !Used.Contains(Expression))
			{
				Visit(Visit, Expression);
			}
		}
	}
	for (UMaterialExpression* Expression : Order)
	{
		WriteExpression(Expression, Out);
	}

	for (const UMaterialExpressionComment* Comment : Collection().EditorComments)
	{
		if (!Comment)
		{
			continue;
		}
		Out += FString::Printf(TEXT("Comment #%s\n"), *Id(Comment)) + Values(Comment, TEXT("  "));
		const TArray<UMaterialExpression*> Inside = NodesIn(Comment);
		Out += Inside.IsEmpty() ? FString() : FString::Printf(TEXT("  Nodes = %s\n"), *FString::JoinBy(Inside, TEXT(", "), [](const UMaterialExpression* Expression) { return TEXT("#") + Id(Expression); }));
	}
	return Out;
}

void FClaireonMaterialScript::WriteExpression(UMaterialExpression* Expression, FString& Out) const
{
	Out += FString::Printf(TEXT("%s #%s\n"), *Id(Expression->GetClass()), *Id(Expression));
	Out += Values(Expression, TEXT("  "));
	// A texture sets the sampler type, another one has to be in the text even when it is the default
	const UMaterialExpressionTextureBase* Sampler = Cast<UMaterialExpressionTextureBase>(Expression);
	if (Sampler && Sampler->Texture && Sampler->SamplerType == Sampler->GetClass()->GetDefaultObject<UMaterialExpressionTextureBase>()->SamplerType
		&& Sampler->SamplerType != UMaterialExpressionTextureBase::GetSamplerTypeForTexture(Sampler->Texture))
	{
		Out += FString::Printf(TEXT("  SamplerType = %s\n"), *StaticEnum<EMaterialSamplerType>()->GetNameStringByValue(Sampler->SamplerType));
	}
	if (const TArray<FGuid>* Attributes = AttributesOf(Expression))
	{
		Out += FString::Printf(TEXT("  Attributes = %s\n"), *FString::JoinBy(*Attributes, TEXT(", "), [](const FGuid& Attribute) { return FMaterialAttributeDefinitionMap::GetAttributeName(Attribute); }));
	}
	const UMaterialExpressionMaterialAttributeLayers* Layers = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression);
	for (int32 Index = 0; Layers && Index < Layers->DefaultLayers.Layers.Num(); ++Index)
	{
		const FString Line = FClaireonMaterialInstanceScript::WriteLayer(Layers->DefaultLayers, Index);
		// A new node has an empty layer
		Out += Line == TEXT("Layer[0] = None") ? FString() : TEXT("  ") + Line + TEXT("\n");
	}
	WriteLinks(Expression, TEXT("  "), Out);
}

FString FClaireonMaterialScript::Values(const UObject* Object, const FString& Indent) const
{
	FString Out;
	TArray<FString> Lines;
	FClaireonPropertyText::Write(Object, Indent).ParseIntoArrayLines(Lines);
	for (const FString& Line : Lines)
	{
		int32 End = Indent.Len();
		while (End < Line.Len() && (FChar::IsAlnum(Line[End]) || Line[End] == TEXT('_')))
		{
			++End;
		}
		const FProperty* Property = Object->GetClass()->FindPropertyByName(FName(*Line.Mid(Indent.Len(), End - Indent.Len())));
		if (Property && (Property->HasAnyPropertyFlags(CPF_InstancedReference) || Property->GetName() == TEXT("DefaultLayers") || Property->GetName() == TEXT("AttributeSetTypes") || Property->GetName() == TEXT("AttributeGetTypes")))
		{
			continue;
		}
		// Pins of composite nodes name their expressions
		if (Line.Contains(Owner->GetPathName() + TEXT(":")) && !Line.Contains(TEXT("=(Expression=")))
		{
			continue;
		}
		Out += Line + TEXT("\n");
	}
	const FString Mark = TEXT("=(Expression=");
	for (int32 At = Out.Find(Mark); At != INDEX_NONE; At = Out.Find(Mark))
	{
		int32 Start = At;
		while (Start > 0 && Out[Start - 1] != TEXT('(') && Out[Start - 1] != TEXT(','))
		{
			--Start;
		}
		int32 End = At + 1;
		int32 Depth = 0;
		bool bQuoted = false;
		do
		{
			bQuoted = Out[End] == TEXT('"') ? !bQuoted : bQuoted;
			Depth += bQuoted ? 0 : Out[End] == TEXT('(') ? 1 : Out[End] == TEXT(')') ? -1 : 0;
			++End;
		} while (End < Out.Len() && Depth > 0);
		if (End < Out.Len() && Out[End] == TEXT(','))
		{
			++End;
		}
		else if (Start > 0 && Out[Start - 1] == TEXT(','))
		{
			--Start;
		}
		Out.RemoveAt(Start, End - Start);
	}
	return Out;
}

void FClaireonMaterialScript::WriteLinks(UMaterialExpression* Expression, const FString& Indent, FString& Out) const
{
	for (const FInputPin& Pin : Inputs(Expression))
	{
		if (UMaterialExpression* Source = Pin.Input->Expression)
		{
			const FString Output = Pin.Input->OutputIndex > 0 ? TEXT(".") + OutputName(Source, Pin.Input->OutputIndex) : FString();
			Out += FString::Printf(TEXT("%s%s <- #%s%s\n"), *Indent, *Pin.Name, *Id(Source), *Output);
		}
	}
	const UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression);
	if (Usage && Usage->Declaration)
	{
		Out += FString::Printf(TEXT("%sDeclaration <- #%s\n"), *Indent, *Id(Usage->Declaration));
	}
}

bool FClaireonMaterialScript::Run(const FString& Script, FString& OutError)
{
	UMaterialExpression* const Root = nullptr;
	const bool bOk = FClaireonTreeText::Run<UMaterialExpression*>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, UMaterialExpression* const* Above, UMaterialExpression*& OutExpression, FString& Error)
		{
			if (Above)
			{
				Error = TEXT("expressions are not nested, connect them with 'Input <- #id'");
				return false;
			}
			return RunNode(Line, OutExpression, Error);
		},
		[this](UMaterialExpression* const& Expression, const FString& Line, FString& Error)
		{
			return RunValue(Expression, Line, Error);
		},
		[this](const FString& Name, FString& Error)
		{
			return Remove(Name, Error);
		},
		OutError, &Root);
	for (int32 Index = 0; bOk && Index < Links.Num(); ++Index)
	{
		FString Error;
		if (!RunLink(Links[Index], Error))
		{
			OutError = FString::Printf(TEXT("script line '%s <- %s': %s"), *Links[Index].Input, *Links[Index].Source, *Error);
			return false;
		}
	}
	for (int32 Index = 0; bOk && Index < NodeLines.Num(); ++Index)
	{
		UMaterialExpressionComment* Comment = CastChecked<UMaterialExpressionComment>(NodeLines[Index].Target);
		FString Error;
		if (Collection().EditorComments.Contains(Comment) && !SetNodes(Comment, NodeLines[Index].Source, Error))
		{
			OutError = FString::Printf(TEXT("script line 'Nodes = %s': %s"), *NodeLines[Index].Source, *Error);
			return false;
		}
	}
	return bOk;
}

bool FClaireonMaterialScript::RunNode(const FClaireonTreeText::FNodeLine& Line, UMaterialExpression*& OutExpression, FString& OutError)
{
	const FString Name = Line.Id.IsEmpty() ? Line.Name : Line.Id;
	UClass* Class = Line.Class.IsEmpty() ? nullptr : ClaireonMaterialHelpers::ResolveExpressionClass(Line.Class, OutError);
	if (!Class && !Line.Class.IsEmpty())
	{
		return false;
	}
	OutExpression = Name.IsEmpty() ? nullptr : Find(Name);
	if (OutExpression)
	{
		if (!Line.Name.IsEmpty())
		{
			OutError = FString::Printf(TEXT("there is an expression '%s' already, write '#%s' to edit it"), *Name, *Name);
			return false;
		}
		if (Class && OutExpression->GetClass() != Class)
		{
			OutError = FString::Printf(TEXT("expression '%s' is a %s, not a %s"), *Name, *Id(OutExpression->GetClass()), *Id(Class));
			return false;
		}
		return true;
	}
	if (!Class)
	{
		OutError = FString::Printf(TEXT("node reference '#%s' not found, material_get_text shows the names"), *Name);
		return false;
	}
	if (Class->IsChildOf<UMaterialExpressionComment>())
	{
		UMaterialExpressionComment* Comment = NewObject<UMaterialExpressionComment>(Owner, NAME_None, RF_Transactional);
		Comment->SizeX = 400;
		Comment->SizeY = 100;
		Collection().AddComment(Comment);
		NewComments.Add(Comment);
		OutExpression = Comment;
	}
	else
	{
		OutExpression = UMaterialEditingLibrary::CreateMaterialExpressionEx(Material, Function, Class);
		NewExpressions.Add(OutExpression);
	}
	OutExpression->Function = Function;
	// The text shows what differs from the class, so a new one starts from there
	if (UMaterialExpressionComponentMask* Mask = Cast<UMaterialExpressionComponentMask>(OutExpression))
	{
		Mask->R = false;
		Mask->G = false;
	}
	if (UMaterialExpressionStaticComponentMaskParameter* Mask = Cast<UMaterialExpressionStaticComponentMaskParameter>(OutExpression))
	{
		Mask->DefaultR = false;
		Mask->DefaultG = false;
	}
	if (UMaterialExpressionTransformPosition* Transform = Cast<UMaterialExpressionTransformPosition>(OutExpression))
	{
		Transform->TransformSourceType = GetDefault<UMaterialExpressionTransformPosition>()->TransformSourceType;
		Transform->TransformType = GetDefault<UMaterialExpressionTransformPosition>()->TransformType;
	}
	if (!Name.IsEmpty())
	{
		// 'Multiply_3' gets the name the engine gives, so it reads back the same
		const int32 Number = Name.Find(TEXT("_"), ESearchCase::IgnoreCase, ESearchDir::FromEnd);
		const FString Full = Number > 0 && Name.Mid(Number + 1).IsNumeric() && Name.Left(Number) == Id(Class) ? TEXT("MaterialExpression") + Name : Name;
		UObject* Old = StaticFindObjectFast(nullptr, Owner, FName(*Full));
		if (Old == OutExpression)
		{
			return true;
		}
		if (Old)
		{
			// An expression that was removed earlier
			if (!Old->IsA<UMaterialExpression>())
			{
				OutError = FString::Printf(TEXT("the name '%s' is taken"), *Name);
				return false;
			}
			Old->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		}
		OutExpression->Rename(*Full, nullptr, REN_DontCreateRedirectors);
	}
	return true;
}

bool FClaireonMaterialScript::RunValue(UMaterialExpression* Expression, const FString& Line, FString& OutError)
{
	FLink Link;
	if (FClaireonTreeText::IsLink(Line) && Line.Split(TEXT("<-"), &Link.Input, &Link.Source))
	{
		Link.Target = Expression;
		Link.Input.TrimStartAndEndInline();
		Link.Source.TrimStartAndEndInline();
		Links.Add(Link);
		return true;
	}
	++ValuesSet;
	if (!Expression)
	{
		return SetAssetValue(Owner, Line, OutError);
	}
	if (Expression->IsA<UMaterialExpressionComment>() && Line.StartsWith(TEXT("Nodes")) && Line.Split(TEXT("="), &Link.Input, &Link.Source))
	{
		Link.Target = Expression;
		Link.Source.TrimStartAndEndInline();
		NodeLines.Add(Link);
		return true;
	}
	Expression->SetFlags(RF_Transactional);
	Expression->Modify();
	UMaterialExpressionMaterialAttributeLayers* Layers = Cast<UMaterialExpressionMaterialAttributeLayers>(Expression);
	if (Layers && FClaireonMaterialInstanceScript::IsLayerLine(Line))
	{
		int32 Gone = INDEX_NONE;
		if (!FClaireonMaterialInstanceScript::RunLayer(Layers->DefaultLayers, Line, Gone, OutError))
		{
			return false;
		}
		Layers->RebuildLayerGraph(/*bReportErrors=*/false);
		return true;
	}
	if (AttributesOf(Expression) && Line.StartsWith(TEXT("Attributes")))
	{
		return SetAttributes(Expression, Line, OutError);
	}
	UMaterialExpressionTextureBase* Sampler = Cast<UMaterialExpressionTextureBase>(Expression);
	const UTexture* OldTexture = Sampler ? Sampler->Texture.Get() : nullptr;
	TMap<FString, FExpressionInput> OldLinks;
	for (const FInputPin& Pin : Inputs(Expression))
	{
		OldLinks.Add(Pin.Name, *Pin.Input);
	}
	if (!FClaireonPropertyText::Apply(Expression, Line, OutError))
	{
		return false;
	}
	if (Sampler && Sampler->Texture != OldTexture)
	{
		Sampler->AutoSetSampleType();
	}
	// A new list of inputs keeps the links of the names that stay
	for (const FInputPin& Pin : Inputs(Expression))
	{
		const FExpressionInput* Old = OldLinks.Find(Pin.Name);
		if (Old && Old->Expression && !Pin.Input->Expression)
		{
			Pin.Input->Connect(Old->OutputIndex, Old->Expression);
		}
	}
	return true;
}

TArray<FGuid>* FClaireonMaterialScript::AttributesOf(UMaterialExpression* Expression)
{
	if (UMaterialExpressionSetMaterialAttributes* Set = Cast<UMaterialExpressionSetMaterialAttributes>(Expression))
	{
		return &Set->AttributeSetTypes;
	}
	UMaterialExpressionGetMaterialAttributes* Get = Cast<UMaterialExpressionGetMaterialAttributes>(Expression);
	return Get ? &Get->AttributeGetTypes : nullptr;
}

bool FClaireonMaterialScript::SetAttributes(UMaterialExpression* Expression, const FString& Line, FString& OutError)
{
	TArray<FString> Names;
	Line.Mid(Line.Find(TEXT("=")) + 1).ParseIntoArray(Names, TEXT(","));
	// Old materials still have attributes that are hidden now
	TArray<FGuid> Known = FMaterialAttributeDefinitionMap::GetOrderedVisibleAttributeList();
	for (int32 Index = 0; Index < MP_MaterialAttributes; ++Index)
	{
		Known.AddUnique(FMaterialAttributeDefinitionMap::GetID(static_cast<EMaterialProperty>(Index)));
	}
	TArray<FGuid> Attributes;
	for (const FString& Name : Names)
	{
		const FGuid* Found = Known.FindByPredicate([&Name](const FGuid& Attribute)
			{
				return FMaterialAttributeDefinitionMap::GetAttributeName(Attribute).Equals(Name.TrimStartAndEnd(), ESearchCase::IgnoreCase);
			});
		if (!Found)
		{
			OutError = FString::Printf(TEXT("value '%s' is no material attribute. Attributes: %s"), *Name.TrimStartAndEnd(),
				*FString::JoinBy(FMaterialAttributeDefinitionMap::GetOrderedVisibleAttributeList(), TEXT(", "), [](const FGuid& Attribute) { return FMaterialAttributeDefinitionMap::GetAttributeName(Attribute); }));
			return false;
		}
		Attributes.AddUnique(*Found);
	}

	if (UMaterialExpressionSetMaterialAttributes* Set = Cast<UMaterialExpressionSetMaterialAttributes>(Expression))
	{
		TArray<FExpressionInput> Pins = { Set->Inputs[0] };
		for (const FGuid& Attribute : Attributes)
		{
			const int32 Old = Set->AttributeSetTypes.Find(Attribute);
			FExpressionInput& Pin = Pins.AddDefaulted_GetRef();
			Pin.InputName = *FMaterialAttributeDefinitionMap::GetDisplayNameForMaterial(Attribute, Material).ToString();
			if (Set->Inputs.IsValidIndex(Old + 1) && Old != INDEX_NONE)
			{
				Pin = Set->Inputs[Old + 1];
			}
		}
		Set->Inputs = Pins;
		Set->AttributeSetTypes = Attributes;
		return true;
	}

	UMaterialExpressionGetMaterialAttributes* Get = CastChecked<UMaterialExpressionGetMaterialAttributes>(Expression);
	const TArray<FGuid> Old = Get->AttributeGetTypes;
	Get->AttributeGetTypes = Attributes;
	Get->Outputs.SetNum(1);
	for (const FGuid& Attribute : Attributes)
	{
		Get->Outputs.Add(FExpressionOutput(*FMaterialAttributeDefinitionMap::GetDisplayNameForMaterial(Attribute, Material).ToString()));
	}
	// Links follow their attribute to its new place
	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Collection().Expressions);
	for (UMaterialExpression* Other : All)
	{
		for (const FInputPin& Pin : Inputs(Other))
		{
			if (Pin.Input->Expression != Get || Pin.Input->OutputIndex == 0)
			{
				continue;
			}
			if (Other)
			{
				Other->SetFlags(RF_Transactional);
				Other->Modify();
			}
			const int32 Now = Old.IsValidIndex(Pin.Input->OutputIndex - 1) ? Attributes.Find(Old[Pin.Input->OutputIndex - 1]) : INDEX_NONE;
			Pin.Input->OutputIndex = Now + 1;
			Pin.Input->Expression = Now == INDEX_NONE ? nullptr : Get;
		}
	}
	return true;
}

bool FClaireonMaterialScript::SetAssetValue(UObject* Asset, const FString& Line, FString& OutError)
{
	FString Path;
	FString Value;
	void* Container = nullptr;
	if (!Line.Split(TEXT("="), &Path, &Value) || Path.EndsWith(TEXT("+")) || Line.StartsWith(TEXT("del ")))
	{
		OutError = TEXT("a value of the asset itself is set with 'Name = value'");
		return false;
	}
	Path.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	const FProperty* Property = ClaireonPropertyUtils::ResolvePropertyByPath(Asset, Path, Container, OutError);
	if (!Property)
	{
		return false;
	}
	if (Path.EndsWith(TEXT("]")) || !Property->HasAnyPropertyFlags(CPF_Edit) || Property->HasAnyPropertyFlags(CPF_InstancedReference))
	{
		OutError = FString::Printf(TEXT("property '%s' cannot be set here, use uobject_apply_script"), *Path);
		return false;
	}
	if (Property->IsA<FObjectPropertyBase>() && Value.StartsWith(TEXT("/")) && !Value.Contains(TEXT(".")))
	{
		Value += TEXT(".") + FPackageName::GetShortName(Value);
	}
	if (Property->IsA<FStrProperty>() && Value.Len() > 1 && Value.StartsWith(TEXT("\"")) && Value.EndsWith(TEXT("\"")))
	{
		Value = Value.Mid(1, Value.Len() - 2).Replace(TEXT("\\n"), TEXT("\n"));
	}
	if (!Property->ImportText_Direct(*Value, Property->ContainerPtrToValuePtr<void>(Container), Asset, PPF_None))
	{
		OutError = FString::Printf(TEXT("property '%s' does not take '%s'"), *Path, *Value);
		return false;
	}
	return true;
}

bool FClaireonMaterialScript::RunLink(const FLink& Link, FString& OutError)
{
	// The script can remove an expression after a line of it
	if (Link.Target && !Collection().Expressions.Contains(Link.Target))
	{
		return true;
	}
	UMaterialExpression* Source = nullptr;
	int32 Output = 0;
	if (Link.Source != TEXT("None"))
	{
		FString Name = Link.Source;
		FString Pin;
		Link.Source.Split(TEXT("."), &Name, &Pin);
		Name.RemoveFromStart(TEXT("#"));
		Source = Find(Name);
		if (!Source || Source->IsA<UMaterialExpressionComment>())
		{
			OutError = FString::Printf(TEXT("node reference '#%s' not found, material_get_text shows the names"), *Name);
			return false;
		}
		TArray<FString> Names;
		for (int32 Index = 0; Index < Source->GetOutputs().Num(); ++Index)
		{
			Names.Add(OutputName(Source, Index));
		}
		Output = Pin.IsEmpty() ? 0 : Names.IndexOfByPredicate([&Pin](const FString& Other) { return Other.Equals(Pin, ESearchCase::IgnoreCase); });
		Output = Output == INDEX_NONE && Pin.IsNumeric() ? FCString::Atoi(*Pin) : Output;
		// A call of a function that is gone has no outputs, its links stay
		if (!Names.IsValidIndex(Output) && !Pin.IsEmpty())
		{
			OutError = FString::Printf(TEXT("pin '%s' not found on '#%s'. Outputs: %s"), *Pin, *Name, *FString::Join(Names, TEXT(", ")));
			return false;
		}
	}

	UObject* Changed = Link.Target ? static_cast<UObject*>(Link.Target) : Owner;
	Changed->SetFlags(RF_Transactional);
	Changed->Modify();
	UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Link.Target);
	if (Usage && Link.Input == TEXT("Declaration"))
	{
		UMaterialExpressionNamedRerouteDeclaration* Declaration = Cast<UMaterialExpressionNamedRerouteDeclaration>(Source);
		if (Source && !Declaration)
		{
			OutError = FString::Printf(TEXT("cannot connect: '#%s' is not a NamedRerouteDeclaration"), *Id(Source));
			return false;
		}
		Usage->Declaration = Declaration;
		Usage->DeclarationGuid = Declaration ? Declaration->VariableGuid : FGuid();
		++LinksMade;
		return true;
	}

	const TArray<FInputPin> Pins = Inputs(Link.Target);
	const FInputPin* Pin = Pins.FindByPredicate([&Link](const FInputPin& Other) { return Other.Name.Equals(Link.Input, ESearchCase::IgnoreCase); });
	if (!Pin)
	{
		OutError = FString::Printf(TEXT("pin '%s' not found on %s. Inputs: %s"), *Link.Input, Link.Target ? *(TEXT("'#") + Id(Link.Target) + TEXT("'")) : TEXT("the material"),
			*FString::JoinBy(Pins, TEXT(", "), [](const FInputPin& Other) { return Other.Name; }));
		if (AttributesOf(Link.Target))
		{
			OutError += TEXT(". Set the list first: 'Attributes = BaseColor, Normal'");
		}
		return false;
	}
	// A loop never compiles. Outputs of a function can depend on different inputs, so a way through one is no loop yet
	const auto IsWide = [](UMaterialExpression* Expression)
	{
		return Expression->IsA<UMaterialExpressionMaterialFunctionCall>() && Expression->GetOutputs().Num() > 1;
	};
	TArray<UMaterialExpression*> Behind = { Source };
	for (int32 Index = 0; Source && Link.Target && !IsWide(Link.Target) && Index < Behind.Num(); ++Index)
	{
		if (IsWide(Behind[Index]))
		{
			continue;
		}
		if (Behind[Index] == Link.Target)
		{
			OutError = FString::Printf(TEXT("cannot connect: '#%s' already feeds '#%s', that makes a loop"), *Id(Link.Target), *Id(Source));
			return false;
		}
		for (const FInputPin& Other : Inputs(Behind[Index]))
		{
			if (Other.Input->Expression)
			{
				Behind.AddUnique(Other.Input->Expression);
			}
		}
	}
	if (Source)
	{
		Pin->Input->Connect(Output, Source);
		Pin->Input->Expression = Source;
	}
	else
	{
		Pin->Input->Expression = nullptr;
		Pin->Input->OutputIndex = 0;
		Pin->Input->SetMask(0, 0, 0, 0, 0);
	}
	++LinksMade;
	return true;
}

bool FClaireonMaterialScript::Remove(const FString& Name, FString& OutError)
{
	UMaterialExpression* Expression = Find(Name);
	if (!Expression)
	{
		OutError = FString::Printf(TEXT("node reference '#%s' not found, material_get_text shows the names"), *Name);
		return false;
	}
	if (UMaterialExpressionComment* Comment = Cast<UMaterialExpressionComment>(Expression))
	{
		Collection().RemoveComment(Comment);
		NewComments.Remove(Comment);
		++Removed;
		return true;
	}
	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Collection().Expressions);
	for (UMaterialExpression* Other : All)
	{
		for (const FInputPin& Pin : Inputs(Other))
		{
			if (Pin.Input->Expression == Expression)
			{
				if (Other)
				{
					Other->SetFlags(RF_Transactional);
					Other->Modify();
				}
				Pin.Input->Expression = nullptr;
			}
		}
		UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Other);
		if (Usage && Usage->Declaration == Expression)
		{
			Usage->Modify();
			Usage->Declaration = nullptr;
		}
	}
	if (Material)
	{
		Material->RemoveExpressionParameter(Expression);
	}
	Collection().RemoveExpression(Expression);
	NewExpressions.Remove(Expression);
	++Removed;
	return true;
}

FIntPoint FClaireonMaterialScript::Size(UMaterialExpression* Expression)
{
	int32 Pins = Expression->GetOutputs().Num();
	int32 InputPins = 0;
	while (Expression->GetInput(InputPins))
	{
		++InputPins;
	}
	Pins = FMath::Max(Pins, InputPins);
	return FIntPoint(Expression->IsA<UMaterialExpressionMaterialFunctionCall>() ? 320 : 240, 70 + Pins * 26 + (Expression->bHidePreviewWindow || Expression->bCollapsed ? 0 : 110));
}

void FClaireonMaterialScript::PlaceNew()
{
	// A box follows its expressions when they make room
	TMap<UMaterialExpression*, FIntPoint> Before;
	TMap<UMaterialExpressionComment*, TArray<UMaterialExpression*>> Groups = Boxes;
	for (UMaterialExpressionComment* Comment : Collection().EditorComments)
	{
		if (Comment && !Boxes.Contains(Comment))
		{
			Groups.Add(Comment, NodesIn(Comment));
		}
	}
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		if (Expression)
		{
			Before.Add(Expression, FIntPoint(Expression->MaterialExpressionEditorX, Expression->MaterialExpressionEditorY));
		}
	}
	ON_SCOPE_EXIT
	{
		for (const TPair<UMaterialExpressionComment*, TArray<UMaterialExpression*>>& Group : Groups)
		{
			const bool bMoved = Group.Value.ContainsByPredicate([&Before](const UMaterialExpression* Each) { return Before.FindRef(Each) != FIntPoint(Each->MaterialExpressionEditorX, Each->MaterialExpressionEditorY); });
			if (Group.Value.IsEmpty() || (!bMoved && !Boxes.Contains(Group.Key)))
			{
				continue;
			}
			FIntRect Box(MAX_int32, MAX_int32, MIN_int32, MIN_int32);
			for (UMaterialExpression* Each : Group.Value)
			{
				const FIntPoint At(Each->MaterialExpressionEditorX, Each->MaterialExpressionEditorY);
				Box.Include(At);
				Box.Include(At + Size(Each));
			}
			Group.Key->SetFlags(RF_Transactional);
			Group.Key->Modify();
			Group.Key->MaterialExpressionEditorX = Box.Min.X - 30;
			Group.Key->MaterialExpressionEditorY = Box.Min.Y - 30 - Group.Key->FontSize * 2;
			Group.Key->SizeX = Box.Width() + 60;
			Group.Key->SizeY = Box.Height() + 60 + Group.Key->FontSize * 2;
		}
	};
	if (NewExpressions.IsEmpty())
	{
		return;
	}
	struct FUser
	{
		UMaterialExpression* Expression = nullptr;
		int32 Pin = 0;
	};
	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Collection().Expressions);
	TMap<UMaterialExpression*, TArray<FUser>> Users;
	for (UMaterialExpression* Expression : All)
	{
		const TArray<FInputPin> Pins = Inputs(Expression);
		for (int32 Index = 0; Index < Pins.Num(); ++Index)
		{
			if (Pins[Index].Input->Expression)
			{
				Users.FindOrAdd(Pins[Index].Input->Expression).Add({ Expression, Index });
			}
		}
	}

	// What an expression feeds is placed before it
	TArray<UMaterialExpression*> Order;
	TSet<UMaterialExpression*> Seen;
	const auto Visit = [&](auto& Self, UMaterialExpression* Expression) -> void
	{
		bool bSeen = false;
		Seen.Add(Expression, &bSeen);
		if (bSeen)
		{
			return;
		}
		for (const FUser& User : Users.FindRef(Expression))
		{
			if (User.Expression)
			{
				Self(Self, User.Expression);
			}
		}
		if (NewExpressions.Contains(Expression))
		{
			Order.Add(Expression);
		}
	};
	for (UMaterialExpression* Expression : NewExpressions)
	{
		Visit(Visit, Expression);
	}

	const auto Rect = [](UMaterialExpression* Expression)
	{
		const FIntPoint At(Expression->MaterialExpressionEditorX, Expression->MaterialExpressionEditorY);
		return FIntRect(At, At + Size(Expression));
	};
	TArray<UMaterialExpression*> Placed;
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		if (Expression && !NewExpressions.Contains(Expression))
		{
			Placed.Add(Expression);
		}
	}
	for (UMaterialExpression* Expression : Order)
	{
		FIntPoint At(0, 0);
		const TArray<FUser> Fed = Users.FindRef(Expression);
		for (int32 Index = 0; Index < Fed.Num(); ++Index)
		{
			const UMaterialExpression* User = Fed[Index].Expression;
			const FIntPoint Right = User ? FIntPoint(User->MaterialExpressionEditorX, User->MaterialExpressionEditorY) : Material ? FIntPoint(Material->EditorX, Material->EditorY) : FIntPoint(0, 0);
			const FIntPoint Left(Right.X - Size(Expression).X - 80, Right.Y + Fed[Index].Pin * 26);
			At = Index == 0 ? Left : FIntPoint(FMath::Min(At.X, Left.X), At.Y);
		}
		for (const FInputPin& Pin : Fed.IsEmpty() ? Inputs(Expression) : TArray<FInputPin>())
		{
			// Feeds nothing, so it goes right of what feeds it
			if (Pin.Input->Expression && Placed.Contains(Pin.Input->Expression))
			{
				const FIntRect Source = Rect(Pin.Input->Expression);
				At = FIntPoint(FMath::Max(At.X, Source.Max.X + 80), Source.Min.Y);
			}
		}
		Expression->MaterialExpressionEditorX = At.X;
		Expression->MaterialExpressionEditorY = At.Y;

		// Sources that are too far right make room to the left with all that feeds them
		TArray<UMaterialExpression*> Behind;
		int32 Shift = 0;
		for (const FInputPin& Pin : Fed.IsEmpty() ? TArray<FInputPin>() : Inputs(Expression))
		{
			if (Pin.Input->Expression && Placed.Contains(Pin.Input->Expression))
			{
				Behind.AddUnique(Pin.Input->Expression);
				Shift = FMath::Max(Shift, Rect(Pin.Input->Expression).Max.X + 80 - At.X);
			}
		}
		for (int32 Index = 0; Shift > 0 && Index < Behind.Num(); ++Index)
		{
			Behind[Index]->Modify();
			Behind[Index]->MaterialExpressionEditorX -= Shift;
			for (const FInputPin& Pin : Inputs(Behind[Index]))
			{
				if (Pin.Input->Expression && Placed.Contains(Pin.Input->Expression))
				{
					Behind.AddUnique(Pin.Input->Expression);
				}
			}
		}

		// Down until nothing is under it
		for (bool bMoved = true; bMoved;)
		{
			bMoved = false;
			for (UMaterialExpression* Other : Placed)
			{
				const FIntRect Taken = Rect(Other);
				const FIntRect Mine = Rect(Expression);
				if (Mine.Min.X < Taken.Max.X + 20 && Taken.Min.X < Mine.Max.X + 20 && Mine.Min.Y < Taken.Max.Y + 20 && Taken.Min.Y < Mine.Max.Y + 20)
				{
					Expression->MaterialExpressionEditorY = Taken.Max.Y + 20;
					bMoved = true;
				}
			}
		}
		Placed.Add(Expression);
	}
}

FString FClaireonMaterialScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d expression(s) added, %d value(s) set, %d link(s), %d removed"), NewExpressions.Num(), ValuesSet, LinksMade, Removed);
	if (!NewExpressions.IsEmpty())
	{
		Out += TEXT("\nnew: ") + FString::JoinBy(NewExpressions, TEXT(", "), [](const UMaterialExpression* Expression) { return Id(Expression); });
	}
	if (!NewComments.IsEmpty())
	{
		Out += TEXT("\nnew comments: ") + FString::JoinBy(NewComments, TEXT(", "), [](const UMaterialExpression* Comment) { return Id(Comment); });
	}
	return Out;
}
