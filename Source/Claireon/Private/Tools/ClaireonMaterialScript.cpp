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
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionConstant3Vector.h"
#include "Materials/MaterialExpressionComposite.h"
#include "Materials/MaterialExpressionGetMaterialAttributes.h"
#include "Materials/MaterialExpressionMaterialFunctionCall.h"
#include "Materials/MaterialExpressionNamedReroute.h"
#include "Materials/MaterialExpressionPinBase.h"
#include "Materials/MaterialExpressionReroute.h"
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
	for (UMaterialExpression* Expression : Shown())
	{
		if (Id(Expression) == Name || Expression->GetName() == Name)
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
	for (UMaterialExpression* Expression : Shown())
	{
		if (Expression->SubgraphExpression == Comment->SubgraphExpression && Box.Contains(FIntPoint(Expression->MaterialExpressionEditorX, Expression->MaterialExpressionEditorY)))
		{
			Out.Add(Expression);
		}
	}
	return Out;
}

bool FClaireonMaterialScript::ParseNodes(const FLink& Line, TArray<UMaterialExpression*> Current, TArray<UMaterialExpression*>& OutNodes, FString& OutError) const
{
	OutNodes = Line.Input.TrimStartAndEnd().EndsWith(TEXT("+")) ? MoveTemp(Current) : TArray<UMaterialExpression*>();
	TArray<FString> Parts;
	Line.Source.ParseIntoArray(Parts, TEXT(","));
	for (FString Part : Parts)
	{
		Part.TrimStartAndEndInline();
		Part.RemoveFromStart(TEXT("#"));
		if (Part == TEXT("None"))
		{
			continue;
		}
		UMaterialExpression* Node = Find(Part);
		if (!Node || (Node->IsA<UMaterialExpressionComment>() && !Line.Target->IsA<UMaterialExpressionComposite>()))
		{
			OutError = FString::Printf(TEXT("node reference '#%s' not found, 'Nodes' takes expressions of the graph"), *Part);
			return false;
		}
		OutNodes.AddUnique(Node);
	}
	return true;
}

bool FClaireonMaterialScript::SetNodes(UMaterialExpressionComment* Comment, const FLink& Line, FString& OutError)
{
	TArray<UMaterialExpression*> Nodes;
	if (!ParseNodes(Line, NodesIn(Comment), Nodes, OutError))
	{
		return false;
	}
	for (const UMaterialExpression* Node : Nodes)
	{
		if (Node->SubgraphExpression != Nodes[0]->SubgraphExpression)
		{
			OutError = FString::Printf(TEXT("'#%s' and '#%s' are not in the same composite"), *Id(Nodes[0]), *Id(Node));
			return false;
		}
		Comment->SubgraphExpression = Node->SubgraphExpression;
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
	if (const UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(Expression))
	{
		for (const UMaterialExpressionPinBase* Base : { Composite->InputExpressions.Get(), Composite->OutputExpressions.Get() })
		{
			for (int32 Index = 0; Base && Index < Base->ReroutePins.Num(); ++Index)
			{
				if (UMaterialExpressionReroute* Reroute = Base->ReroutePins[Index].Expression)
				{
					Out.Add({ &Reroute->Input, (Base == Composite->OutputExpressions ? TEXT("Outputs.") : TEXT("")) + PinName(Base, Index), Reroute });
				}
			}
		}
		return Out;
	}
	const UMaterialExpressionMaterialFunctionCall* Call = Cast<UMaterialExpressionMaterialFunctionCall>(Expression);
	const TArray<FGuid>* Attributes = Cast<UMaterialExpressionSetMaterialAttributes>(Expression) ? AttributesOf(Expression) : nullptr;
	for (int32 Index = 0; Expression && Expression->GetInput(Index); ++Index)
	{
		if (Attributes && Attributes->IsValidIndex(Index - 1))
		{
			Out.Add({ Expression->GetInput(Index), FMaterialAttributeDefinitionMap::GetAttributeName((*Attributes)[Index - 1]), Expression });
			continue;
		}
		const FName Name = Call ? Call->GetInputNameWithType(Index, false) : Expression->GetInputName(Index);
		Out.Add({ Expression->GetInput(Index), Name.IsNone() ? FString(TEXT("Input")) : Name.ToString(), Expression });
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
			Self(Self, NodeOf(Pin.Input->Expression));
		}
		if (const UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression))
		{
			Self(Self, Usage->Declaration);
		}
	};
	for (const FInputPin& Pin : Inputs(nullptr))
	{
		Visit(Visit, NodeOf(Pin.Input->Expression));
	}
	const TArray<UMaterialExpression*> All = Shown();
	TSet<UMaterialExpression*> Used;
	for (UMaterialExpression* Expression : All)
	{
		for (const FInputPin& Pin : Inputs(Expression))
		{
			Used.Add(NodeOf(Pin.Input->Expression));
		}
	}
	for (const bool bEnds : { true, false })
	{
		for (UMaterialExpression* Expression : All)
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
	if (const UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(Expression))
	{
		for (const UMaterialExpressionPinBase* Base : { Composite->InputExpressions.Get(), Composite->OutputExpressions.Get() })
		{
			if (Base && !Base->ReroutePins.IsEmpty())
			{
				Out += FString::Printf(TEXT("  %s = %s\n"), Base == Composite->InputExpressions ? TEXT("Inputs") : TEXT("Outputs"), *FString::JoinBy(Base->ReroutePins, TEXT(", "), [](const FCompositeReroute& Pin) { return Pin.Name.ToString(); }));
			}
		}
		TArray<FString> Nodes;
		for (const UMaterialExpression* Each : Shown())
		{
			if (Each->SubgraphExpression == Composite)
			{
				Nodes.Add(TEXT("#") + Id(Each));
			}
		}
		for (const UMaterialExpressionComment* Comment : Collection().EditorComments)
		{
			// A box with nodes is where they are
			if (Comment && Comment->SubgraphExpression == Composite && NodesIn(Comment).IsEmpty())
			{
				Nodes.Add(TEXT("#") + Id(Comment));
			}
		}
		Out += Nodes.IsEmpty() ? FString() : FString::Printf(TEXT("  Nodes = %s\n"), *FString::Join(Nodes, TEXT(", ")));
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
			const FCompositePin From = PinOf(Source);
			const FString Output = From.Composite ? TEXT(".") + From.Name : Pin.Input->OutputIndex > 0 ? TEXT(".") + OutputName(Source, Pin.Input->OutputIndex) : FString();
			Out += FString::Printf(TEXT("%s%s <- #%s%s\n"), *Indent, *Pin.Name, *Id(NodeOf(Source)), *Output);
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
	// Math is made of expressions that add links of their own
	for (int32 Index = 0; bOk && Index < Links.Num(); ++Index)
	{
		const FString Source = Links[Index].Source;
		if (IsPlain(Source))
		{
			continue;
		}
		FString Result;
		FString Error;
		int32 At = 0;
		if (!ParseMath(Source, At, 0, Result, Error) || At < Source.Len())
		{
			OutError = FString::Printf(TEXT("script line '%s <- %s': %s"), *Links[Index].Input, *Source, Error.IsEmpty() ? *FString::Printf(TEXT("'%s' is not expected"), *Source.Mid(At)) : *Error);
			return false;
		}
		if (Result.IsNumeric())
		{
			UMaterialExpression* Constant = MakeMathNode(TEXT("Constant"), Error);
			CastChecked<UMaterialExpressionConstant>(Constant)->R = FCString::Atof(*Result);
			Result = TEXT("#") + Id(Constant);
		}
		Links[Index].Source = Result;
	}
	for (int32 Index = 0; bOk && Index < Links.Num(); ++Index)
	{
		FString Error;
		if (!RunLink(Links[Index], Error))
		{
			OutError = FString::Printf(TEXT("script line '%s <- %s': %s"), *Links[Index].Input, *Links[Index].Source, *Error);
			return false;
		}
	}
	// A comment box goes where its nodes are
	for (const bool bComposites : { true, false })
	{
		for (int32 Index = 0; bOk && Index < NodeLines.Num(); ++Index)
		{
			UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(NodeLines[Index].Target);
			UMaterialExpressionComment* Comment = Cast<UMaterialExpressionComment>(NodeLines[Index].Target);
			FString Error;
			if (bComposites ? Collection().Expressions.Contains(Composite) && !SetMembers(Composite, NodeLines[Index], Error) : Collection().EditorComments.Contains(Comment) && !SetNodes(Comment, NodeLines[Index], Error))
			{
				OutError = FString::Printf(TEXT("script line 'Nodes = %s': %s"), *NodeLines[Index].Source, *Error);
				return false;
			}
		}
	}
	if (bOk)
	{
		Route();
	}
	return bOk;
}

UMaterialExpression* FClaireonMaterialScript::NodeOf(UMaterialExpression* Expression) const
{
	UMaterialExpressionComposite* Composite = PinOf(Expression).Composite;
	return Composite ? Composite : Expression;
}

FString FClaireonMaterialScript::PinName(const UMaterialExpressionPinBase* Base, int32 Index)
{
	const FName Name = Base->ReroutePins[Index].Name;
	const int32 First = Base->ReroutePins.IndexOfByPredicate([Name](const FCompositeReroute& Pin) { return Pin.Name == Name; });
	return First == Index && !Name.IsNone() ? Name.ToString() : FString::FromInt(Index);
}

FClaireonMaterialScript::FCompositePin FClaireonMaterialScript::PinOf(const UMaterialExpression* Expression) const
{
	UMaterialExpressionComposite* Composite = Expression && Expression->IsA<UMaterialExpressionReroute>() ? Cast<UMaterialExpressionComposite>(Expression->SubgraphExpression) : nullptr;
	for (const bool bOutput : { false, true })
	{
		const UMaterialExpressionPinBase* Base = !Composite ? nullptr : bOutput ? Composite->OutputExpressions.Get() : Composite->InputExpressions.Get();
		for (int32 Index = 0; Base && Index < Base->ReroutePins.Num(); ++Index)
		{
			if (Base->ReroutePins[Index].Expression == Expression)
			{
				return { Composite, bOutput, (bOutput ? TEXT("") : TEXT("Inputs.")) + PinName(Base, Index) };
			}
		}
	}
	return FCompositePin();
}

TArray<UMaterialExpression*> FClaireonMaterialScript::Shown() const
{
	TArray<UMaterialExpression*> Out;
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		if (Expression && !Expression->IsA<UMaterialExpressionPinBase>() && !PinOf(Expression).Composite)
		{
			Out.Add(Expression);
		}
	}
	return Out;
}

void FClaireonMaterialScript::MakePinBases(UMaterialExpressionComposite* Composite)
{
	for (const bool bOutput : { false, true })
	{
		TObjectPtr<UMaterialExpressionPinBase>& Base = bOutput ? Composite->OutputExpressions : Composite->InputExpressions;
		if (!Base)
		{
			Base = CastChecked<UMaterialExpressionPinBase>(UMaterialEditingLibrary::CreateMaterialExpressionEx(Material, Function, UMaterialExpressionPinBase::StaticClass()));
			Base->Function = Function;
			Base->PinDirection = bOutput ? EGPD_Input : EGPD_Output;
			Base->SubgraphExpression = Composite;
			ToPlace.Add(Base);
		}
	}
}

UMaterialExpression* FClaireonMaterialScript::AddPin(UMaterialExpressionComposite* Composite, bool bOutput, FName Name)
{
	MakePinBases(Composite);
	UMaterialExpressionPinBase* Base = bOutput ? Composite->OutputExpressions : Composite->InputExpressions;
	UMaterialExpressionReroute* Reroute = CastChecked<UMaterialExpressionReroute>(UMaterialEditingLibrary::CreateMaterialExpressionEx(Material, Function, UMaterialExpressionReroute::StaticClass()));
	Reroute->Function = Function;
	Reroute->SubgraphExpression = Composite;
	Base->SetFlags(RF_Transactional);
	Base->Modify();
	Base->ReroutePins.Add(FCompositeReroute(Name, Reroute));
	return Reroute;
}

void FClaireonMaterialScript::SetPins(UMaterialExpressionComposite* Composite, bool bOutput, const FString& Line)
{
	FString Left;
	FString Right;
	Line.Split(TEXT("="), &Left, &Right);
	TArray<FString> Names;
	Right.ParseIntoArray(Names, TEXT(","));
	MakePinBases(Composite);
	UMaterialExpressionPinBase* Base = bOutput ? Composite->OutputExpressions : Composite->InputExpressions;
	Base->SetFlags(RF_Transactional);
	Base->Modify();
	TArray<FCompositeReroute> Old = Base->ReroutePins;
	if (Left.TrimEnd().EndsWith(TEXT("+")))
	{
		Old.Reset();
	}
	else
	{
		Base->ReroutePins.Reset();
	}
	for (const FString& Name : Names)
	{
		const FName Wanted(*Name.TrimStartAndEnd());
		const int32 Index = Old.IndexOfByPredicate([Wanted](const FCompositeReroute& Pin) { return Pin.Name == Wanted; });
		if (Index != INDEX_NONE)
		{
			Base->ReroutePins.Add(Old[Index]);
			Old.RemoveAt(Index);
		}
		else if (!Wanted.IsNone())
		{
			AddPin(Composite, bOutput, Wanted);
		}
	}
	for (const FCompositeReroute& Pin : Old)
	{
		Discard(Pin.Expression);
	}
}

bool FClaireonMaterialScript::SetMembers(UMaterialExpressionComposite* Composite, const FLink& Line, FString& OutError)
{
	TArray<UMaterialExpression*> Current;
	for (UMaterialExpression* Expression : Shown())
	{
		if (Expression->SubgraphExpression == Composite)
		{
			Current.Add(Expression);
		}
	}
	for (UMaterialExpressionComment* Comment : Collection().EditorComments)
	{
		if (Comment && Comment->SubgraphExpression == Composite && NodesIn(Comment).IsEmpty())
		{
			Current.Add(Comment);
		}
	}
	TArray<UMaterialExpression*> Nodes;
	if (!ParseNodes(Line, Current, Nodes, OutError))
	{
		return false;
	}
	for (const UMaterialExpression* Outer = Composite; Outer; Outer = Outer->SubgraphExpression)
	{
		if (Nodes.Contains(Outer))
		{
			OutError = FString::Printf(TEXT("the composite '#%s' cannot hold '#%s', it is inside of it"), *Id(Composite), *Id(Outer));
			return false;
		}
	}
	// A box goes with its nodes when all of them go
	TMap<UMaterialExpressionComment*, UMaterialExpression*> Followers;
	for (UMaterialExpressionComment* Comment : Collection().EditorComments)
	{
		const TArray<UMaterialExpression*> Inside = Comment ? NodesIn(Comment) : TArray<UMaterialExpression*>();
		if (!Inside.IsEmpty() && !Inside.ContainsByPredicate([&Nodes](UMaterialExpression* Each) { return !Nodes.Contains(Each); }))
		{
			Followers.Add(Comment, Inside[0]);
		}
	}
	const auto Move = [this](UMaterialExpression* Node, UMaterialExpression* To, bool bPlace)
	{
		Node->SetFlags(RF_Transactional);
		Node->Modify();
		Node->SubgraphExpression = To;
		if (bPlace && !Node->IsA<UMaterialExpressionComment>())
		{
			ToPlace.AddUnique(Node);
		}
	};
	for (UMaterialExpression* Node : Current)
	{
		if (!Nodes.Contains(Node))
		{
			Move(Node, Composite->SubgraphExpression, /*bPlace=*/true);
		}
	}
	for (UMaterialExpression* Node : Nodes)
	{
		if (Node->SubgraphExpression != Composite)
		{
			// The first nodes of a composite keep their layout
			Move(Node, Composite, !Current.IsEmpty());
		}
	}
	for (const TPair<UMaterialExpressionComment*, UMaterialExpression*>& Follower : Followers)
	{
		if (Follower.Key->SubgraphExpression != Follower.Value->SubgraphExpression)
		{
			Move(Follower.Key, Follower.Value->SubgraphExpression, /*bPlace=*/false);
		}
	}
	return true;
}

void FClaireonMaterialScript::Expand(UMaterialExpressionComposite* Composite)
{
	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Shown());
	for (UMaterialExpression* Expression : All)
	{
		for (const FInputPin& Pin : Inputs(Expression))
		{
			while (PinOf(Pin.Input->Expression).Composite == Composite && Expression != Composite)
			{
				if (Pin.Node)
				{
					Pin.Node->SetFlags(RF_Transactional);
					Pin.Node->Modify();
				}
				const FExpressionInput Behind = CastChecked<UMaterialExpressionReroute>(Pin.Input->Expression)->Input;
				Pin.Input->Expression = Behind.Expression;
				if (Behind.Expression)
				{
					Pin.Input->Connect(Behind.OutputIndex, Behind.Expression);
				}
			}
		}
	}
	All.Append(Collection().EditorComments);
	for (UMaterialExpression* Expression : All)
	{
		if (Expression && Expression->SubgraphExpression == Composite)
		{
			Expression->SetFlags(RF_Transactional);
			Expression->Modify();
			Expression->SubgraphExpression = Composite->SubgraphExpression;
			if (!Expression->IsA<UMaterialExpressionComment>())
			{
				ToPlace.AddUnique(Expression);
			}
		}
	}
	for (UMaterialExpressionPinBase* Base : { Composite->InputExpressions.Get(), Composite->OutputExpressions.Get() })
	{
		for (const FCompositeReroute& Pin : Base ? Base->ReroutePins : TArray<FCompositeReroute>())
		{
			Collection().RemoveExpression(Pin.Expression);
		}
		Collection().RemoveExpression(Base);
		ToPlace.Remove(Base);
	}
}

void FClaireonMaterialScript::Route()
{
	const auto From = [this](const UMaterialExpression* Source)
	{
		const FCompositePin Pin = PinOf(Source);
		return Cast<UMaterialExpressionComposite>(Pin.Composite && Pin.bOutput ? Pin.Composite->SubgraphExpression : Source->SubgraphExpression);
	};
	const auto To = [this](const UMaterialExpression* Target)
	{
		const FCompositePin Pin = PinOf(Target);
		return Target ? Cast<UMaterialExpressionComposite>(Pin.Composite && !Pin.bOutput ? Pin.Composite->SubgraphExpression : Target->SubgraphExpression) : nullptr;
	};
	const auto Holds = [](const UMaterialExpression* Outer, const UMaterialExpression* Inner)
	{
		while (Inner && Inner != Outer)
		{
			Inner = Inner->SubgraphExpression;
		}
		return Inner == Outer;
	};
	const auto Through = [this](UMaterialExpressionComposite* Composite, bool bOutput, FExpressionInput& Source, const FString& Name)
	{
		MakePinBases(Composite);
		for (const FCompositeReroute& Pin : (bOutput ? Composite->OutputExpressions : Composite->InputExpressions)->ReroutePins)
		{
			if (Pin.Expression && Pin.Expression->Input.Expression == Source.Expression && Pin.Expression->Input.OutputIndex == Source.OutputIndex)
			{
				Source.Expression = Pin.Expression;
				Source.OutputIndex = 0;
				return;
			}
		}
		FString Unique = Name;
		const auto IsTaken = [Composite](const FString& Wanted)
		{
			const auto Same = [&Wanted](const FCompositeReroute& Pin) { return Pin.Name == FName(*Wanted); };
			return Composite->InputExpressions->ReroutePins.ContainsByPredicate(Same) || Composite->OutputExpressions->ReroutePins.ContainsByPredicate(Same);
		};
		for (int32 Number = 2; IsTaken(Unique); ++Number)
		{
			Unique = FString::Printf(TEXT("%s %d"), *Name, Number);
		}
		UMaterialExpressionReroute* Reroute = CastChecked<UMaterialExpressionReroute>(AddPin(Composite, bOutput, *Unique));
		Reroute->Input.Connect(Source.OutputIndex, Source.Expression);
		Source.Expression = Reroute;
		Source.OutputIndex = 0;
		NewPins.Add(FString::Printf(TEXT("#%s.%s%s"), *Id(Composite), bOutput ? TEXT("") : TEXT("Inputs."), *Unique));
	};

	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Shown());
	for (UMaterialExpression* Expression : All)
	{
		for (const FInputPin& Pin : Inputs(Expression))
		{
			if (!Pin.Input->Expression || From(Pin.Input->Expression) == To(Pin.Node))
			{
				continue;
			}
			if (Pin.Node)
			{
				Pin.Node->SetFlags(RF_Transactional);
				Pin.Node->Modify();
			}
			FExpressionInput Source = *Pin.Input;
			while (PinOf(Source.Expression).Composite)
			{
				Source = FExpressionInput(CastChecked<UMaterialExpressionReroute>(Source.Expression)->Input);
			}
			Pin.Input->Expression = Source.Expression;
			if (!Source.Expression)
			{
				continue;
			}
			FString Name = Pin.Name.Replace(TEXT("Outputs."), TEXT("")).Replace(TEXT(","), TEXT(""));
			UMaterialExpressionComposite* const Target = To(Pin.Node);
			while (!Holds(From(Source.Expression), Target))
			{
				Through(From(Source.Expression), /*bOutput=*/true, Source, Name);
			}
			Name = Source.Expression->HasAParameterName() ? Source.Expression->GetParameterName().ToString() : Name;
			while (From(Source.Expression) != Target)
			{
				UMaterialExpressionComposite* Composite = Target;
				while (Composite->SubgraphExpression != From(Source.Expression))
				{
					Composite = CastChecked<UMaterialExpressionComposite>(Composite->SubgraphExpression);
				}
				Through(Composite, /*bOutput=*/false, Source, Name);
			}
			Pin.Input->Connect(Source.OutputIndex, Source.Expression);
		}
	}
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
		ToPlace.Add(OutExpression);
	}
	OutExpression->Function = Function;
	if (UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(OutExpression))
	{
		// The title is the name from the script
		Composite->SubgraphName = Line.Name.IsEmpty() ? Composite->SubgraphName : Line.Name;
		MakePinBases(Composite);
	}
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
			// or a pin of a composite, the text does not show its name
			Old->Rename(nullptr, Collection().Expressions.Contains(Old) ? Owner : GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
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
	UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(Expression);
	if ((Composite || Expression->IsA<UMaterialExpressionComment>()) && Line.StartsWith(TEXT("Nodes")) && Line.Split(TEXT("="), &Link.Input, &Link.Source))
	{
		Link.Target = Expression;
		Link.Source.TrimStartAndEndInline();
		NodeLines.Add(Link);
		return true;
	}
	Expression->SetFlags(RF_Transactional);
	Expression->Modify();
	if (Composite && Line.Contains(TEXT("=")) && (Line.StartsWith(TEXT("Inputs")) || Line.StartsWith(TEXT("Outputs"))))
	{
		SetPins(Composite, Line.StartsWith(TEXT("Outputs")), Line);
		return true;
	}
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
	All.Append(Shown());
	for (UMaterialExpression* Other : All)
	{
		for (const FInputPin& Pin : Inputs(Other))
		{
			if (Pin.Input->Expression != Get || Pin.Input->OutputIndex == 0)
			{
				continue;
			}
			if (Pin.Node)
			{
				Pin.Node->SetFlags(RF_Transactional);
				Pin.Node->Modify();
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

bool FClaireonMaterialScript::IsPlain(const FString& Source) const
{
	if (!Source.StartsWith(TEXT("#")))
	{
		return !Source.IsEmpty() && FChar::IsAlpha(Source[0]) && !Source.Contains(TEXT("("));
	}
	FString Name = Source.Mid(1);
	FString Pin;
	Source.Mid(1).Split(TEXT("."), &Name, &Pin);
	if (!Source.Contains(TEXT("*")) && !Source.Contains(TEXT("/")) && !Source.Contains(TEXT("+")) && !Source.Contains(TEXT("^")) && !Source.Contains(TEXT("-")))
	{
		return !IsSwizzle(Name, Pin);
	}
	// The name of an output can have such signs too
	UMaterialExpression* Expression = Find(Name);
	for (int32 Index = 0; Expression && Index < Expression->GetOutputs().Num(); ++Index)
	{
		if (OutputName(Expression, Index).Equals(Pin, ESearchCase::IgnoreCase))
		{
			return true;
		}
	}
	return Expression && Expression->IsA<UMaterialExpressionComposite>();
}

bool FClaireonMaterialScript::IsSwizzle(const FString& Name, const FString& Channels) const
{
	UMaterialExpression* Expression = Find(Name);
	if (!Expression || Channels.IsEmpty() || Channels.Len() > 4 || Expression->IsA<UMaterialExpressionComposite>())
	{
		return false;
	}
	for (const TCHAR Letter : Channels)
	{
		if (!FCString::Strchr(TEXT("rgbaxyzw"), Letter))
		{
			return false;
		}
	}
	for (int32 Index = 0; Index < Expression->GetOutputs().Num(); ++Index)
	{
		if (OutputName(Expression, Index).Equals(Channels, ESearchCase::IgnoreCase))
		{
			return false;
		}
	}
	return true;
}

UMaterialExpression* FClaireonMaterialScript::MakeMathNode(const FString& Class, FString& OutError)
{
	FClaireonTreeText::FNodeLine Line;
	Line.Class = Class;
	UMaterialExpression* Expression = nullptr;
	return RunNode(Line, Expression, OutError) ? Expression : nullptr;
}

void FClaireonMaterialScript::Feed(UMaterialExpression* Expression, const FString& Input, const FString& Value)
{
	if (!Value.IsNumeric())
	{
		Links.Add({Expression, Input, Value});
		return;
	}
	// Many expressions have a number for an input without a link
	for (TFieldIterator<FFloatProperty> It(Expression->GetClass()); It; ++It)
	{
		if (It->GetMetaData(TEXT("OverridingInputProperty")).Equals(Input, ESearchCase::IgnoreCase))
		{
			It->SetPropertyValue_InContainer(Expression, FCString::Atof(*Value));
			return;
		}
	}
	FString Ignored;
	UMaterialExpression* Constant = MakeMathNode(TEXT("Constant"), Ignored);
	CastChecked<UMaterialExpressionConstant>(Constant)->R = FCString::Atof(*Value);
	Links.Add({Expression, Input, TEXT("#") + Id(Constant)});
}

bool FClaireonMaterialScript::ParseMath(const FString& Text, int32& At, const int32 Level, FString& Out, FString& OutError)
{
	const auto Skip = [&Text, &At]()
	{
		while (At < Text.Len() && FChar::IsWhitespace(Text[At]))
		{
			++At;
		}
	};
	const TCHAR* const Signs = Level == 0 ? TEXT("+-") : Level == 1 ? TEXT("*/") : TEXT("^");
	if (Level == 3)
	{
		return ParseMathAtom(Text, At, Out, OutError);
	}
	if (!ParseMath(Text, At, Level + 1, Out, OutError))
	{
		return false;
	}
	for (Skip(); At < Text.Len() && FCString::Strchr(Signs, Text[At]); Skip())
	{
		const TCHAR Sign = Text[At++];
		const FString Left = Out;
		FString Right;
		if (!ParseMath(Text, At, Level + 1, Right, OutError))
		{
			return false;
		}
		if (Left.IsNumeric() && Right.IsNumeric())
		{
			const float A = FCString::Atof(*Left);
			const float B = FCString::Atof(*Right);
			Out = FString::SanitizeFloat(Sign == TEXT('+') ? A + B : Sign == TEXT('-') ? A - B : Sign == TEXT('*') ? A * B : Sign == TEXT('^') ? FMath::Pow(A, B) : B != 0.0f ? A / B : 0.0f);
			continue;
		}
		UMaterialExpression* Node = MakeMathNode(Sign == TEXT('+') ? TEXT("Add") : Sign == TEXT('-') ? TEXT("Subtract") : Sign == TEXT('*') ? TEXT("Multiply") : Sign == TEXT('^') ? TEXT("Power") : TEXT("Divide"), OutError);
		Feed(Node, Sign == TEXT('^') ? TEXT("Base") : TEXT("A"), Left);
		Feed(Node, Sign == TEXT('^') ? TEXT("Exponent") : TEXT("B"), Right);
		Out = TEXT("#") + Id(Node);
	}
	return true;
}

bool FClaireonMaterialScript::ParseMathAtom(const FString& Text, int32& At, FString& Out, FString& OutError)
{
	if (!ParseMathValue(Text, At, Out, OutError))
	{
		return false;
	}
	while (At < Text.Len() && Text[At] == TEXT('.') && !Out.IsNumeric())
	{
		const int32 From = ++At;
		while (At < Text.Len() && (FChar::IsAlnum(Text[At]) || Text[At] == TEXT('_')))
		{
			++At;
		}
		const FString Channels = Text.Mid(From, At - From);
		if (Out.Contains(TEXT(".")) || !IsSwizzle(Out.Mid(1), Channels))
		{
			Out += TEXT(".") + Channels;
			continue;
		}
		UMaterialExpressionComponentMask* Mask = CastChecked<UMaterialExpressionComponentMask>(MakeMathNode(TEXT("ComponentMask"), OutError));
		Mask->R = Channels.Contains(TEXT("r")) || Channels.Contains(TEXT("x"));
		Mask->G = Channels.Contains(TEXT("g")) || Channels.Contains(TEXT("y"));
		Mask->B = Channels.Contains(TEXT("b")) || Channels.Contains(TEXT("z"));
		Mask->A = Channels.Contains(TEXT("a")) || Channels.Contains(TEXT("w"));
		Links.Add({Mask, Inputs(Mask)[0].Name, Out});
		Out = TEXT("#") + Id(Mask);
	}
	return true;
}

bool FClaireonMaterialScript::ParseMathValue(const FString& Text, int32& At, FString& Out, FString& OutError)
{
	while (At < Text.Len() && FChar::IsWhitespace(Text[At]))
	{
		++At;
	}
	if (At >= Text.Len())
	{
		OutError = TEXT("the line ends too early");
		return false;
	}
	const int32 From = At;
	const auto TakeWord = [&Text, &At](const TCHAR* More)
	{
		const int32 Start = At;
		while (At < Text.Len() && (FChar::IsAlnum(Text[At]) || Text[At] == TEXT('_') || FCString::Strchr(More, Text[At])))
		{
			++At;
		}
		return Text.Mid(Start, At - Start);
	};
	if (Text[At] == TEXT('('))
	{
		++At;
		if (!ParseMath(Text, At, 0, Out, OutError))
		{
			return false;
		}
		if (At >= Text.Len() || Text[At] != TEXT(')'))
		{
			OutError = TEXT("a ')' is missing");
			return false;
		}
		++At;
		return true;
	}
	if (Text[At] == TEXT('-'))
	{
		++At;
		FString Value;
		if (!ParseMathAtom(Text, At, Value, OutError))
		{
			return false;
		}
		Out = Value.IsNumeric() ? FString::SanitizeFloat(-FCString::Atof(*Value)) : FString();
		if (Out.IsEmpty())
		{
			UMaterialExpression* Node = MakeMathNode(TEXT("Multiply"), OutError);
			Feed(Node, TEXT("A"), Value);
			Feed(Node, TEXT("B"), TEXT("-1"));
			Out = TEXT("#") + Id(Node);
		}
		return true;
	}
	if (FChar::IsDigit(Text[At]) || Text[At] == TEXT('.'))
	{
		while (At < Text.Len() && (FChar::IsDigit(Text[At]) || Text[At] == TEXT('.')))
		{
			++At;
		}
		Out = Text.Mid(From, At - From);
		return true;
	}
	if (Text[At] == TEXT('#'))
	{
		++At;
		Out = TEXT("#") + TakeWord(TEXT(""));
		return true;
	}
	const FString Name = TakeWord(TEXT(""));
	if (Name.IsEmpty() || At >= Text.Len() || Text[At] != TEXT('('))
	{
		OutError = FString::Printf(TEXT("'%s' is no number, '#id' or 'Expression(...)'"), *Text.Mid(From));
		return false;
	}
	++At;
	return ParseMathCall(Text, At, Name, Out, OutError);
}

bool FClaireonMaterialScript::ParseMathCall(const FString& Text, int32& At, const FString& Name, FString& Out, FString& OutError)
{
	static const TMap<FString, FString> Short = {
		{TEXT("lerp"), TEXT("LinearInterpolate")}, {TEXT("sin"), TEXT("Sine")}, {TEXT("cos"), TEXT("Cosine")}, {TEXT("pow"), TEXT("Power")}, {TEXT("sqrt"), TEXT("SquareRoot")},
		{TEXT("dot"), TEXT("DotProduct")}, {TEXT("cross"), TEXT("CrossProduct")}, {TEXT("append"), TEXT("AppendVector")}, {TEXT("uv"), TEXT("TextureCoordinate")}, {TEXT("rgb"), TEXT("Constant3Vector")}};
	const FString* Full = Short.Find(Name.ToLower());
	UMaterialExpression* Node = MakeMathNode(Full ? *Full : Name, OutError);
	if (!Node)
	{
		return false;
	}
	TArray<FString> Numbers;
	int32 Count = 0;
	for (;;)
	{
		while (At < Text.Len() && FChar::IsWhitespace(Text[At]))
		{
			++At;
		}
		if (At < Text.Len() && Text[At] == TEXT(')'))
		{
			++At;
			break;
		}
		// 'Name = value' is an input or a property
		int32 End = At;
		while (End < Text.Len() && (FChar::IsAlnum(Text[End]) || Text[End] == TEXT('_') || Text[End] == TEXT('.')))
		{
			++End;
		}
		const FString Key = Text.Mid(At, End - At);
		while (End < Text.Len() && FChar::IsWhitespace(Text[End]))
		{
			++End;
		}
		const bool bNamed = !Key.IsEmpty() && End < Text.Len() && Text[End] == TEXT('=');
		const TArray<FInputPin> Pins = Inputs(Node);
		const bool bInput = bNamed && Pins.ContainsByPredicate([&Key](const FInputPin& Pin) { return Pin.Name.Equals(Key, ESearchCase::IgnoreCase); });
		At = bNamed ? End + 1 : At;
		if (bNamed && !bInput)
		{
			int32 Depth = 0;
			bool bQuoted = false;
			const int32 From = At;
			for (; At < Text.Len() && (bQuoted || Depth > 0 || (Text[At] != TEXT(',') && Text[At] != TEXT(')'))); ++At)
			{
				bQuoted = Text[At] == TEXT('"') ? !bQuoted : bQuoted;
				Depth += Text[At] == TEXT('(') ? 1 : Text[At] == TEXT(')') ? -1 : 0;
			}
			if (!RunValue(Node, Key + TEXT(" = ") + Text.Mid(From, At - From).TrimStartAndEnd(), OutError))
			{
				return false;
			}
		}
		else
		{
			FString Value;
			if (!ParseMath(Text, At, 0, Value, OutError))
			{
				return false;
			}
			if (Node->IsA<UMaterialExpressionConstant3Vector>() && Value.IsNumeric())
			{
				Numbers.Add(Value);
			}
			else if (!bInput && !Pins.IsValidIndex(Count))
			{
				OutError = FString::Printf(TEXT("%s has %d input(s): %s"), *Id(Node->GetClass()), Pins.Num(), *FString::JoinBy(Pins, TEXT(", "), [](const FInputPin& Pin) { return Pin.Name; }));
				return false;
			}
			else
			{
				Feed(Node, bInput ? Key : Pins[Count++].Name, Value);
			}
		}
		while (At < Text.Len() && FChar::IsWhitespace(Text[At]))
		{
			++At;
		}
		if (At < Text.Len() && Text[At] == TEXT(','))
		{
			++At;
		}
		else if (At >= Text.Len() || Text[At] != TEXT(')'))
		{
			OutError = FString::Printf(TEXT("a ',' or ')' is missing in %s(...)"), *Name);
			return false;
		}
	}
	if (UMaterialExpressionConstant3Vector* Color = Cast<UMaterialExpressionConstant3Vector>(Node))
	{
		if (Numbers.Num() != 3)
		{
			OutError = TEXT("rgb takes three numbers, append(append(r, g), b) joins outputs");
			return false;
		}
		Color->Constant = FLinearColor(FCString::Atof(*Numbers[0]), FCString::Atof(*Numbers[1]), FCString::Atof(*Numbers[2]));
	}
	Out = TEXT("#") + Id(Node);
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
		TArray<UMaterialExpression*> Reroutes;
		const UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(Source);
		for (const UMaterialExpressionPinBase* Base : { Composite ? Composite->OutputExpressions.Get() : nullptr, Composite ? Composite->InputExpressions.Get() : nullptr })
		{
			for (int32 Index = 0; Base && Index < Base->ReroutePins.Num(); ++Index)
			{
				Names.Add((Base == Composite->InputExpressions ? TEXT("Inputs.") : TEXT("")) + PinName(Base, Index));
				Reroutes.Add(Base->ReroutePins[Index].Expression);
			}
		}
		for (int32 Index = 0; !Composite && Index < Source->GetOutputs().Num(); ++Index)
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
		if (Composite)
		{
			Source = Reroutes.IsValidIndex(Output) ? Reroutes[Output] : nullptr;
			Output = 0;
			if (!Source)
			{
				OutError = FString::Printf(TEXT("the composite '#%s' has no output yet, 'Outputs = Result' makes one"), *Name);
				return false;
			}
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
	for (int32 Index = 0; Source && Link.Target && !IsWide(Pin->Node) && Index < Behind.Num(); ++Index)
	{
		if (IsWide(Behind[Index]))
		{
			continue;
		}
		if (Behind[Index] == Pin->Node)
		{
			OutError = FString::Printf(TEXT("cannot connect: '#%s' already feeds '#%s', that makes a loop"), *Id(Link.Target), *Id(NodeOf(Source)));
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
	if (Pin->Node)
	{
		Pin->Node->SetFlags(RF_Transactional);
		Pin->Node->Modify();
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
	if (UMaterialExpressionComposite* Composite = Cast<UMaterialExpressionComposite>(Expression))
	{
		Expand(Composite);
	}
	Discard(Expression);
	NewExpressions.Remove(Expression);
	++Removed;
	return true;
}

void FClaireonMaterialScript::Discard(UMaterialExpression* Expression)
{
	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Shown());
	for (UMaterialExpression* Other : All)
	{
		for (const FInputPin& Pin : Inputs(Other))
		{
			if (Pin.Input->Expression == Expression)
			{
				if (Pin.Node)
				{
					Pin.Node->SetFlags(RF_Transactional);
					Pin.Node->Modify();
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
	ToPlace.Remove(Expression);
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
	const bool bNoPreview = Expression->bHidePreviewWindow || Expression->bCollapsed || Expression->IsA<UMaterialExpressionComposite>() || Expression->IsA<UMaterialExpressionPinBase>();
	return FIntPoint(Expression->IsA<UMaterialExpressionMaterialFunctionCall>() ? 320 : 240, 70 + Pins * 26 + (bNoPreview ? 0 : 110));
}

void FClaireonMaterialScript::PlaceNew()
{
	// A box follows its expressions when they make room
	TMap<UMaterialExpression*, FIntPoint> Before;
	FBoxes Groups = Boxes;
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
			const FIntRect Box = BoxRect(Groups, Group.Key);
			Group.Key->SetFlags(RF_Transactional);
			Group.Key->Modify();
			Group.Key->MaterialExpressionEditorX = Box.Min.X;
			Group.Key->MaterialExpressionEditorY = Box.Min.Y;
			Group.Key->SizeX = Box.Width();
			Group.Key->SizeY = Box.Height();
		}
	};
	if (ToPlace.IsEmpty())
	{
		return;
	}
	TArray<UMaterialExpression*> All = { nullptr };
	All.Append(Shown());
	FUsers Users;
	TMap<UMaterialExpression*, TArray<UMaterialExpression*>> Sources;
	for (UMaterialExpression* Expression : All)
	{
		const TArray<FInputPin> Pins = Inputs(Expression);
		for (int32 Index = 0; Index < Pins.Num(); ++Index)
		{
			if (Pins[Index].Input->Expression)
			{
				// Inside of a composite its pins are nodes of their own
				const FCompositePin Fed = PinOf(Pins[Index].Node);
				const FCompositePin Feeds = PinOf(Pins[Index].Input->Expression);
				UMaterialExpression* User = Fed.Composite && Fed.bOutput ? Fed.Composite->OutputExpressions.Get() : Expression;
				UMaterialExpression* Source = Feeds.Composite && !Feeds.bOutput ? Feeds.Composite->InputExpressions.Get() : NodeOf(Pins[Index].Input->Expression);
				Users.FindOrAdd(Source).Add({ User, Fed.Composite && Fed.bOutput ? Index - Fed.Composite->InputExpressions->ReroutePins.Num() : Index });
				Sources.FindOrAdd(User).AddUnique(Source);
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
		if (ToPlace.Contains(Expression))
		{
			Order.Add(Expression);
		}
	};
	for (UMaterialExpression* Expression : ToPlace)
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
		if (Expression && !ToPlace.Contains(Expression) && !PinOf(Expression).Composite)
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
		for (UMaterialExpression* Feeding : Fed.IsEmpty() ? Sources.FindRef(Expression) : TArray<UMaterialExpression*>())
		{
			// Feeds nothing, so it goes right of what feeds it
			if (Placed.Contains(Feeding))
			{
				const FIntRect Source = Rect(Feeding);
				At = FIntPoint(FMath::Max(At.X, Source.Max.X + 80), Source.Min.Y);
			}
		}
		Expression->MaterialExpressionEditorX = At.X;
		Expression->MaterialExpressionEditorY = At.Y;

		// Sources that are too far right make room to the left with all that feeds them
		TArray<UMaterialExpression*> Behind;
		int32 Shift = 0;
		for (UMaterialExpression* Feeding : Fed.IsEmpty() ? TArray<UMaterialExpression*>() : Sources.FindRef(Expression))
		{
			if (Placed.Contains(Feeding))
			{
				Behind.AddUnique(Feeding);
				Shift = FMath::Max(Shift, Rect(Feeding).Max.X + 80 - At.X);
			}
		}
		for (int32 Index = 0; Shift > 0 && Index < Behind.Num(); ++Index)
		{
			Behind[Index]->Modify();
			Behind[Index]->MaterialExpressionEditorX -= Shift;
			for (UMaterialExpression* Feeding : Sources.FindRef(Behind[Index]))
			{
				if (Placed.Contains(Feeding))
				{
					Behind.AddUnique(Feeding);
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
				if (Other->SubgraphExpression == Expression->SubgraphExpression && Mine.Min.X < Taken.Max.X + 20 && Taken.Min.X < Mine.Max.X + 20 && Mine.Min.Y < Taken.Max.Y + 20 && Taken.Min.Y < Mine.Max.Y + 20)
				{
					Expression->MaterialExpressionEditorY = Taken.Max.Y + 20;
					bMoved = true;
				}
			}
		}
		Placed.Add(Expression);
	}
	if (Boxes.IsEmpty())
	{
		return;
	}
	for (UMaterialExpression* Expression : Collection().Expressions)
	{
		// A named reroute has no wire, still its box goes left of what uses it
		UMaterialExpressionNamedRerouteUsage* Usage = Cast<UMaterialExpressionNamedRerouteUsage>(Expression);
		if (Usage && Usage->Declaration)
		{
			Users.FindOrAdd(Usage->Declaration).Add({ Usage, 0 });
		}
	}
	SeparateBoxes(Users);
}

bool FClaireonMaterialScript::IsInside(const TArray<UMaterialExpression*>& Inner, const TArray<UMaterialExpression*>& Outer)
{
	return !Inner.IsEmpty() && Inner.Num() < Outer.Num() && !Inner.ContainsByPredicate([&Outer](UMaterialExpression* Each) { return !Outer.Contains(Each); });
}

FIntRect FClaireonMaterialScript::BoxRect(const FBoxes& Groups, UMaterialExpressionComment* Comment)
{
	const TArray<UMaterialExpression*>& Nodes = Groups[Comment];
	FIntRect Out(MAX_int32, MAX_int32, MIN_int32, MIN_int32);
	for (UMaterialExpression* Node : Nodes)
	{
		const FIntPoint At(Node->MaterialExpressionEditorX, Node->MaterialExpressionEditorY);
		Out.Include(At);
		Out.Include(At + Size(Node));
	}
	for (const TPair<UMaterialExpressionComment*, TArray<UMaterialExpression*>>& Other : Groups)
	{
		if (Other.Key != Comment && IsInside(Other.Value, Nodes))
		{
			Out.Union(BoxRect(Groups, Other.Key));
		}
	}
	// Room for the title above the nodes
	return FIntRect(Out.Min - FIntPoint(30, 30 + Comment->FontSize * 2), Out.Max + FIntPoint(30, 30));
}

void FClaireonMaterialScript::SeparateBoxes(const FUsers& Users)
{
	// Small boxes first, a big one moves them as they are
	TArray<TArray<UMaterialExpression*>> Parts;
	Boxes.GenerateValueArray(Parts);
	Parts.StableSort([](const TArray<UMaterialExpression*>& A, const TArray<UMaterialExpression*>& B) { return A.Num() < B.Num(); });
	TSet<UMaterialExpression*> Graphs;
	for (const TArray<UMaterialExpression*>& Part : Parts)
	{
		SeparateNodes(Part, Users);
		Graphs.Add(Part[0]->SubgraphExpression);
	}
	for (const UMaterialExpression* Graph : Graphs)
	{
		TArray<UMaterialExpression*> Nodes;
		for (UMaterialExpression* Expression : Collection().Expressions)
		{
			if (Expression && Expression->SubgraphExpression == Graph && !PinOf(Expression).Composite)
			{
				Nodes.Add(Expression);
			}
		}
		SeparateNodes(Nodes, Users);
	}
}

void FClaireonMaterialScript::SeparateNodes(const TArray<UMaterialExpression*>& Nodes, const FUsers& Users)
{
	struct FPart
	{
		TArray<UMaterialExpression*> Nodes;
		FIntRect Rect;
		bool bNew = true;
	};
	TArray<FPart> Parts;
	for (UMaterialExpression* Node : Nodes)
	{
		const FIntPoint At(Node->MaterialExpressionEditorX, Node->MaterialExpressionEditorY);
		Parts.Add({ { Node }, FIntRect(At, At + Size(Node)), ToPlace.Contains(Node) });
	}
	for (const TPair<UMaterialExpressionComment*, TArray<UMaterialExpression*>>& Box : Boxes)
	{
		if (!IsInside(Box.Value, Nodes))
		{
			continue;
		}
		// All that shares a node with the box moves with it
		FPart Whole;
		Whole.Rect = BoxRect(Boxes, Box.Key);
		for (int32 Index = Parts.Num() - 1; Index >= 0; --Index)
		{
			if (Parts[Index].Nodes.ContainsByPredicate([&Box](UMaterialExpression* Each) { return Box.Value.Contains(Each); }))
			{
				Whole.Nodes.Append(Parts[Index].Nodes);
				Whole.Rect.Union(Parts[Index].Rect);
				Whole.bNew &= Parts[Index].bNew;
				Parts.RemoveAt(Index);
			}
		}
		Parts.Add(MoveTemp(Whole));
	}
	Parts.StableSort([](const FPart& A, const FPart& B) { return A.Rect.Min.Y < B.Rect.Min.Y; });
	TMap<UMaterialExpression*, int32> PartOf;
	TArray<FIntRect> Taken;
	int32 Right = MIN_int32;
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		for (UMaterialExpression* Node : Parts[Index].Nodes)
		{
			PartOf.Add(Node, Index);
		}
		Right = FMath::Max(Right, Parts[Index].Rect.Max.X);
		if (!Parts[Index].bNew)
		{
			Taken.Add(Parts[Index].Rect);
		}
	}

	const bool bAllNew = Taken.IsEmpty();

	// What a part feeds is placed before it
	TArray<int32> Order;
	TSet<int32> Seen;
	const auto Visit = [&](auto& Self, int32 Index) -> void
	{
		bool bSeen = false;
		Seen.Add(Index, &bSeen);
		if (bSeen)
		{
			return;
		}
		for (UMaterialExpression* Node : Parts[Index].Nodes)
		{
			for (const FUser& User : Users.FindRef(Node))
			{
				if (const int32* Fed = PartOf.Find(User.Expression))
				{
					Self(Self, *Fed);
				}
			}
		}
		Order.Add(Index);
	};
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		Visit(Visit, Index);
	}

	TSet<int32> Placed;
	for (const int32 Index : Order)
	{
		FPart& Part = Parts[Index];
		Placed.Add(Index);
		if (!Part.bNew)
		{
			continue;
		}
		// Left of all it feeds, level with the first pin
		FIntPoint At(Right - Part.Rect.Width(), bAllNew && !Taken.IsEmpty() ? Taken[0].Min.Y : Part.Rect.Min.Y);
		bool bFeeds = false;
		for (UMaterialExpression* Node : Part.Nodes)
		{
			for (const FUser& User : Users.FindRef(Node))
			{
				const int32* Fed = PartOf.Find(User.Expression);
				if (User.Expression ? !Fed || *Fed == Index || !Placed.Contains(*Fed) : !Material)
				{
					continue;
				}
				const int32 Left = Fed ? Parts[*Fed].Rect.Min.X : Material->EditorX;
				const int32 Pin = (Fed ? User.Expression->MaterialExpressionEditorY : Material->EditorY) + User.Pin * 26;
				At = FIntPoint(bFeeds ? FMath::Min(At.X, Left - 80 - Part.Rect.Width()) : Left - 80 - Part.Rect.Width(), bFeeds ? At.Y : Pin - (Node->MaterialExpressionEditorY - Part.Rect.Min.Y));
				bFeeds = true;
			}
		}

		// The nearest free place above or below
		TArray<int32> Heights = { At.Y };
		TArray<FIntRect> Near;
		for (const FIntRect& Other : Taken)
		{
			if (At.X < Other.Max.X + 30 && Other.Min.X < At.X + Part.Rect.Width() + 30)
			{
				Near.Add(Other);
				Heights.Add(Other.Max.Y + 30);
				Heights.Add(Other.Min.Y - 30 - Part.Rect.Height());
			}
		}
		Heights.StableSort([&At](int32 A, int32 B) { return FMath::Abs(A - At.Y) < FMath::Abs(B - At.Y); });
		const int32* Free = Heights.FindByPredicate([&Near, &Part](int32 Height)
		{
			return !Near.ContainsByPredicate([&Part, Height](const FIntRect& Other) { return Height < Other.Max.Y + 30 && Other.Min.Y < Height + Part.Rect.Height() + 30; });
		});
		const FIntPoint Move(At.X - Part.Rect.Min.X, (Free ? *Free : At.Y) - Part.Rect.Min.Y);
		for (UMaterialExpression* Node : Part.Nodes)
		{
			Node->MaterialExpressionEditorX += Move.X;
			Node->MaterialExpressionEditorY += Move.Y;
		}
		Part.Rect += Move;
		Taken.Add(Part.Rect);
	}
}

FString FClaireonMaterialScript::Report() const
{
	FString Out = FString::Printf(TEXT("%d expression(s) added, %d value(s) set, %d link(s), %d removed"), NewExpressions.Num(), ValuesSet, LinksMade, Removed);
	if (!NewExpressions.IsEmpty())
	{
		Out += TEXT("\nnew: ") + FString::JoinBy(NewExpressions, TEXT(", "), [](const UMaterialExpression* Expression) { return Id(Expression); });
	}
	if (!NewPins.IsEmpty())
	{
		Out += TEXT("\nnew pins: ") + FString::Join(NewPins, TEXT(", "));
	}
	if (!NewComments.IsEmpty())
	{
		Out += TEXT("\nnew comments: ") + FString::JoinBy(NewComments, TEXT(", "), [](const UMaterialExpression* Comment) { return Id(Comment); });
	}
	return Out;
}
