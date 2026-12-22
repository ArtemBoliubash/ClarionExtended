// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonMetaSoundScript.h"
#include "Tools/ClaireonTableText.h"

#include "MetasoundAssetBase.h"
#include "MetasoundAssetManager.h"
#include "MetasoundDocumentBuilderRegistry.h"
#include "MetasoundFrontendDataTypeRegistry.h"
#include "MetasoundFrontendDocumentIdGenerator.h"
#include "MetasoundFrontendNodeTemplateRegistry.h"
#include "MetasoundFrontendSearchEngine.h"
#include "MetasoundUObjectRegistry.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateInput.h"
#include "NodeTemplates/MetasoundFrontendNodeTemplateReroute.h"
#include "Misc/PackageName.h"

using namespace Metasound::Frontend;

FClaireonMetaSoundScript::FClaireonMetaSoundScript(UObject* InAsset, FMetaSoundFrontendDocumentBuilder& InBuilder)
	: Asset(InAsset)
	, Builder(InBuilder)
{
}

const FMetasoundFrontendGraph& FClaireonMetaSoundScript::Graph() const
{
	return Builder.FindConstBuildGraphChecked();
}

FString FClaireonMetaSoundScript::Id(const FGuid& Node)
{
	return Node.ToString(EGuidFormats::Digits).Left(8);
}

void FClaireonMetaSoundScript::SplitType(FString& Name, FString& OutType)
{
	for (int32 Index = 0; Index < Name.Len(); ++Index)
	{
		FString Type = Name.Mid(Index + 1).TrimStartAndEnd();
		Type.RemoveFromEnd(TEXT(" constructor"));
		if (Name[Index] == TEXT(':') && IDataTypeRegistry::Get().IsRegistered(FName(*Type.TrimEnd())))
		{
			OutType = Name.Mid(Index + 1).TrimStartAndEnd();
			Name = Name.Left(Index).TrimEnd();
			return;
		}
	}
	Name.Split(TEXT(":"), &Name, &OutType, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	Name.TrimEndInline();
}

const FMetasoundFrontendVertex& FClaireonMetaSoundScript::ValuePin(const TArray<FMetasoundFrontendVertex>& Pins)
{
	const FMetasoundFrontendVertex* Pin = Pins.FindByPredicate([](const FMetasoundFrontendVertex& Each) { return !Each.TypeName.ToString().EndsWith(TEXT(":Variable")); });
	return Pin ? *Pin : Pins.Last();
}

FString FClaireonMetaSoundScript::PinNames(const TArray<FMetasoundFrontendVertex>& Pins)
{
	return FString::JoinBy(Pins, TEXT(", "), [](const FMetasoundFrontendVertex& Pin) { return Pin.Name.ToString() + TEXT(":") + Pin.TypeName.ToString(); });
}

FVector2D FClaireonMetaSoundScript::Place(const FMetasoundFrontendNode& Node)
{
	for (const TPair<FGuid, FVector2D>& Location : Node.Style.Display.Locations)
	{
		return Location.Value;
	}
	return FVector2D::ZeroVector;
}

const FMetasoundFrontendNode* FClaireonMetaSoundScript::Find(const FString& Name, FString& OutError) const
{
	if (const FGuid* Named = Names.Find(Name))
	{
		return Builder.FindNode(*Named);
	}
	const FMetasoundFrontendNode* Found = nullptr;
	for (const FMetasoundFrontendNode& Node : Graph().Nodes)
	{
		if (Name.Len() >= 4 && Node.GetID().ToString(EGuidFormats::Digits).StartsWith(Name, ESearchCase::IgnoreCase))
		{
			if (Found)
			{
				OutError = FString::Printf(TEXT("node reference '#%s' fits several nodes, write more of the id"), *Name);
				return nullptr;
			}
			Found = &Node;
		}
	}
	OutError = FString::Printf(TEXT("node reference '#%s' not found, metasound_get_text shows the ids"), *Name);
	return Found;
}

const FMetasoundFrontendVertex* FClaireonMetaSoundScript::FindPin(const TArray<FMetasoundFrontendVertex>& Pins, const FString& Name) const
{
	// Some names end with a space
	return Pins.FindByPredicate([&Name](const FMetasoundFrontendVertex& Pin) { return Pin.Name.ToString().TrimEnd().Equals(Name.TrimEnd(), ESearchCase::IgnoreCase); });
}

FName FClaireonMetaSoundScript::FindMember(const FString& Kind, const FString& Name) const
{
	const auto InList = [&Name](const auto& Members)
	{
		const auto* Found = Members.FindByPredicate([&Name](const auto& Each) { return Each.Name.ToString().TrimEnd().Equals(Name.TrimEnd(), ESearchCase::IgnoreCase); });
		return Found ? Found->Name : FName();
	};
	const FMetasoundFrontendClassInterface& Interface = Builder.GetConstDocumentChecked().RootGraph.GetDefaultInterface();
	return Kind == TEXT("Inputs.") ? InList(Interface.Inputs) : Kind == TEXT("Outputs.") ? InList(Interface.Outputs) : InList(Graph().Variables);
}

EMetasoundFrontendClassType FClaireonMetaSoundScript::ClassType(const FMetasoundFrontendNode& Node) const
{
	const FMetasoundFrontendClass* Class = Builder.FindDependency(Node.ClassID);
	return Class ? Class->Metadata.GetType() : EMetasoundFrontendClassType::Invalid;
}

bool FClaireonMetaSoundScript::IsTemplate(const FMetasoundFrontendNode& Node, const FMetasoundFrontendClassName& Name) const
{
	const FMetasoundFrontendClass* Class = Builder.FindDependency(Node.ClassID);
	return Class && Class->Metadata.GetClassName() == Name;
}

bool FClaireonMetaSoundScript::IsHidden(const FMetasoundFrontendNode& Node) const
{
	const EMetasoundFrontendClassType Type = ClassType(Node);
	return Type == EMetasoundFrontendClassType::Input || Type == EMetasoundFrontendClassType::Variable || Type == EMetasoundFrontendClassType::VariableAccessor
		|| Type == EMetasoundFrontendClassType::VariableDeferredAccessor || IsTemplate(Node, FInputNodeTemplate::ClassName) || IsTemplate(Node, FRerouteNodeTemplate::ClassName);
}

bool FClaireonMetaSoundScript::IsFromInterface(const FName Name, const bool bInput) const
{
	for (const FMetasoundFrontendVersion& Version : Builder.GetConstDocumentChecked().Interfaces)
	{
		FMetasoundFrontendInterface Interface;
		if (!ISearchEngine::Get().FindInterfaceWithHighestVersion(Version.Name, Interface))
		{
			continue;
		}
		if (bInput ? Interface.Inputs.ContainsByPredicate([Name](const FMetasoundFrontendClassInput& Input) { return Input.Name == Name; })
			: Interface.Outputs.ContainsByPredicate([Name](const FMetasoundFrontendClassOutput& Output) { return Output.Name == Name; }))
		{
			return true;
		}
	}
	return false;
}

FString FClaireonMetaSoundScript::ClassText(const FMetasoundFrontendClass& Class) const
{
	// The manager lists all assets some time after the start of the editor, what this asset uses is loaded with it
	for (const FMetasoundAssetBase* Used : Builder.GetMetasoundAsset().GetReferencedAssets())
	{
		const TScriptInterface<const IMetaSoundDocumentInterface> Document = Used ? Used->GetOwningAsset() : nullptr;
		if (Document && Document->GetConstDocument().RootGraph.Metadata.GetClassName() == Class.Metadata.GetClassName())
		{
			return Document.GetObject()->GetPackage()->GetName();
		}
	}
	const IMetaSoundAssetManager& Assets = IMetaSoundAssetManager::GetChecked();
	if (Assets.IsAssetClass(Class.Metadata))
	{
		const FTopLevelAssetPath Path = Assets.FindAssetPath(FMetaSoundAssetKey(Class.Metadata));
		if (Path.IsValid())
		{
			return Path.GetPackageName().ToString();
		}
	}
	FString Name = Class.Metadata.GetClassName().ToString().Replace(TEXT(" "), TEXT("_"));
	Name.RemoveFromStart(TEXT("UE."));
	return Name;
}

bool FClaireonMetaSoundScript::FindClass(const FString& Text, FMetasoundFrontendClass& OutClass, FString& OutError) const
{
	TArray<FString> Similar;
	TArray<FString> Words;
	Text.ParseIntoArray(Words, TEXT("."));
	const FString Word = Words.IsValidIndex(0) ? Words[0].Replace(TEXT("_"), TEXT("")) : FString();
	for (const FMetasoundFrontendClass& Class : ISearchEngine::Get().FindAllClasses(false))
	{
		if (Class.Metadata.GetType() != EMetasoundFrontendClassType::External)
		{
			continue;
		}
		const FString Full = Class.Metadata.GetClassName().ToString().Replace(TEXT(" "), TEXT("_"));
		FString Short = Full;
		Short.RemoveFromStart(TEXT("UE."));
		if (Full.Equals(Text, ESearchCase::IgnoreCase) || Short.Equals(Text, ESearchCase::IgnoreCase))
		{
			OutClass = Class;
			return true;
		}
		if (Similar.Num() < 15 && !Word.IsEmpty() && Short.Replace(TEXT("_"), TEXT("")).Contains(Word))
		{
			Similar.Add(Short);
		}
	}
	OutError = FString::Printf(TEXT("node class '%s' not found%s"), *Text, Similar.IsEmpty() ? TEXT("") : *(TEXT(". Similar: ") + FString::Join(Similar, TEXT(", "))));
	return false;
}

FString FClaireonMetaSoundScript::LiteralText(const FMetasoundFrontendLiteral& Literal, const FName Type)
{
	const auto Number = [Type](const int32 Value)
	{
		const TSharedPtr<const IEnumDataTypeInterface> Enum = IDataTypeRegistry::Get().GetEnumInterfaceForDataType(Type);
		for (const IEnumDataTypeInterface::FGenericInt32Entry& Entry : Enum ? Enum->GetAllEntries() : TArray<IEnumDataTypeInterface::FGenericInt32Entry>())
		{
			if (Entry.Value == Value)
			{
				FString Name = Entry.Name.ToString();
				Name.Split(TEXT("::"), nullptr, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				return Name;
			}
		}
		return FString::FromInt(Value);
	};
	const auto Quoted = [](const FString& Text)
	{
		return TEXT("\"") + Text.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")).Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")) + TEXT("\"");
	};
	const auto List = [](const auto& Values, auto&& Text) { return TEXT("(") + FString::JoinBy(Values, TEXT(","), Text) + TEXT(")"); };
	const auto Flag = [](const bool bValue) { return FString(bValue ? TEXT("True") : TEXT("False")); };
	const auto Object = [](const UObject* Value)
	{
		// The name of an asset is known from its package
		return Value && Value->IsAsset() && Value->GetName() == FPackageName::GetShortName(Value->GetPackage()) ? Value->GetPackage()->GetName() : GetPathNameSafe(Value);
	};

	bool bValue = false;
	int32 Integer = 0;
	float Float = 0.f;
	FString String;
	UObject* Value = nullptr;
	TArray<bool> Flags;
	TArray<int32> Integers;
	TArray<float> Floats;
	TArray<FString> Strings;
	TArray<UObject*> Objects;
	switch (Literal.GetType())
	{
	case EMetasoundFrontendLiteralType::Boolean: Literal.TryGet(bValue); return Flag(bValue);
	case EMetasoundFrontendLiteralType::Integer: Literal.TryGet(Integer); return Number(Integer);
	case EMetasoundFrontendLiteralType::Float: Literal.TryGet(Float); return FString::SanitizeFloat(Float, 0);
	case EMetasoundFrontendLiteralType::String: Literal.TryGet(String); return Quoted(String);
	case EMetasoundFrontendLiteralType::UObject: Literal.TryGet(Value); return Object(Value);
	case EMetasoundFrontendLiteralType::BooleanArray: Literal.TryGet(Flags); return List(Flags, Flag);
	case EMetasoundFrontendLiteralType::IntegerArray: Literal.TryGet(Integers); return List(Integers, Number);
	case EMetasoundFrontendLiteralType::FloatArray: Literal.TryGet(Floats); return List(Floats, [](const float Each) { return FString::SanitizeFloat(Each, 0); });
	case EMetasoundFrontendLiteralType::StringArray: Literal.TryGet(Strings); return List(Strings, Quoted);
	case EMetasoundFrontendLiteralType::UObjectArray: Literal.TryGet(Objects); return List(Objects, Object);
	default: return IDataTypeRegistry::Get().GetUClassForDataType(Type) ? TEXT("None") : TEXT("Default");
	}
}

bool FClaireonMetaSoundScript::ParseLiteral(const FString& Text, const FName Type, FMetasoundFrontendLiteral& Out, FString& OutError)
{
	const IDataTypeRegistry& Types = IDataTypeRegistry::Get();
	if (Text == TEXT("Default"))
	{
		Out.SetFromLiteral(Types.CreateDefaultLiteral(Type));
		return true;
	}
	const EMetasoundFrontendLiteralType Wanted = static_cast<EMetasoundFrontendLiteralType>(Types.GetDesiredLiteralType(Type));
	const bool bArray = Wanted >= EMetasoundFrontendLiteralType::NoneArray && Wanted < EMetasoundFrontendLiteralType::Invalid;
	TArray<FString> Items;
	FString Inner = Text;
	if (bArray)
	{
		if (!Text.StartsWith(TEXT("(")) || !Text.EndsWith(TEXT(")")))
		{
			OutError = FString::Printf(TEXT("'%s' is a list, write it as (1,2)"), *Type.ToString());
			return false;
		}
		Inner = Text.Mid(1, Text.Len() - 2);
	}
	// A comma in quotes does not end an item
	FString Item;
	bool bQuoted = false;
	for (int32 Index = 0; Index < Inner.Len(); ++Index)
	{
		if (Inner[Index] == TEXT('\\') && Index + 1 < Inner.Len())
		{
			Item += Inner.Mid(Index++, 2);
			continue;
		}
		bQuoted ^= Inner[Index] == TEXT('"');
		if (bArray && !bQuoted && Inner[Index] == TEXT(','))
		{
			Items.Add(Item.TrimStartAndEnd());
			Item.Reset();
			continue;
		}
		Item += Inner[Index];
	}
	if (!bArray || !Item.TrimStartAndEnd().IsEmpty())
	{
		Items.Add(Item.TrimStartAndEnd());
	}

	TArray<bool> Flags;
	TArray<int32> Integers;
	TArray<float> Floats;
	TArray<FString> Strings;
	TArray<UObject*> Objects;
	for (const FString& Each : Items)
	{
		bool bOk = true;
		switch (Wanted)
		{
		case EMetasoundFrontendLiteralType::Boolean:
		case EMetasoundFrontendLiteralType::BooleanArray:
			bOk = Each.Equals(TEXT("True"), ESearchCase::IgnoreCase) || Each.Equals(TEXT("False"), ESearchCase::IgnoreCase);
			Flags.Add(Each.ToBool());
			break;
		case EMetasoundFrontendLiteralType::Integer:
		case EMetasoundFrontendLiteralType::IntegerArray:
		{
			int32 Value = FCString::Atoi(*Each);
			bOk = Each.IsNumeric();
			TArray<FString> Entries;
			const TSharedPtr<const IEnumDataTypeInterface> Enum = Types.GetEnumInterfaceForDataType(Type);
			for (const IEnumDataTypeInterface::FGenericInt32Entry& Entry : Enum ? Enum->GetAllEntries() : TArray<IEnumDataTypeInterface::FGenericInt32Entry>())
			{
				FString Name = Entry.Name.ToString();
				Name.Split(TEXT("::"), nullptr, &Name, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
				Entries.Add(Name);
				if (Name.Equals(Each, ESearchCase::IgnoreCase))
				{
					Value = Entry.Value;
					bOk = true;
				}
			}
			if (!bOk && !Entries.IsEmpty())
			{
				OutError = FString::Printf(TEXT("'%s' is no value of '%s'. Values: %s"), *Each, *Type.ToString(), *FString::Join(Entries, TEXT(", ")));
				return false;
			}
			Integers.Add(Value);
			break;
		}
		case EMetasoundFrontendLiteralType::Float:
		case EMetasoundFrontendLiteralType::FloatArray:
			bOk = Each.IsNumeric();
			Floats.Add(FCString::Atof(*Each));
			break;
		case EMetasoundFrontendLiteralType::String:
		case EMetasoundFrontendLiteralType::StringArray:
		{
			FString Value = Each;
			if (Value.Len() >= 2 && Value.StartsWith(TEXT("\"")) && Value.EndsWith(TEXT("\"")))
			{
				Value = Value.Mid(1, Value.Len() - 2).ReplaceEscapedCharWithChar();
			}
			Strings.Add(Value);
			break;
		}
		case EMetasoundFrontendLiteralType::UObject:
		case EMetasoundFrontendLiteralType::UObjectArray:
		{
			UObject* Object = Each == TEXT("None") ? nullptr : LoadObject<UObject>(nullptr, *Each, nullptr, LOAD_NoWarn | LOAD_Quiet);
			if (Each != TEXT("None") && !Object)
			{
				OutError = FString::Printf(TEXT("failed to load '%s'"), *Each);
				return false;
			}
			const UClass* Class = Types.GetUClassForDataType(Type);
			bOk = !Object || !Class || Object->IsA(Class);
			Objects.Add(Object);
			break;
		}
		default:
			OutError = FString::Printf(TEXT("'%s' takes no value, only a link"), *Type.ToString());
			return false;
		}
		if (!bOk)
		{
			OutError = FString::Printf(TEXT("'%s' is no value of the type '%s'"), *Each, *Type.ToString());
			return false;
		}
	}
	switch (Wanted)
	{
	case EMetasoundFrontendLiteralType::Boolean: Out.Set(Flags[0]); break;
	case EMetasoundFrontendLiteralType::Integer: Out.Set(Integers[0]); break;
	case EMetasoundFrontendLiteralType::Float: Out.Set(Floats[0]); break;
	case EMetasoundFrontendLiteralType::String: Out.Set(Strings[0]); break;
	case EMetasoundFrontendLiteralType::UObject: Out.Set(Objects[0]); break;
	case EMetasoundFrontendLiteralType::BooleanArray: Out.Set(Flags); break;
	case EMetasoundFrontendLiteralType::IntegerArray: Out.Set(Integers); break;
	case EMetasoundFrontendLiteralType::FloatArray: Out.Set(Floats); break;
	case EMetasoundFrontendLiteralType::StringArray: Out.Set(Strings); break;
	case EMetasoundFrontendLiteralType::UObjectArray: Out.Set(Objects); break;
	default:
		OutError = FString::Printf(TEXT("'%s' takes no value, only a link"), *Type.ToString());
		return false;
	}
	return true;
}

FString FClaireonMetaSoundScript::SourceText(const FGuid& Node, const FGuid& Vertex) const
{
	FGuid At = Node;
	FGuid Pin = Vertex;
	// Every step passes one node, more steps than nodes would be a loop
	for (int32 Step = 0; Step <= Graph().Nodes.Num(); ++Step)
	{
		const FMetasoundFrontendNode* Source = nullptr;
		const FMetasoundFrontendVertex* Output = Builder.FindNodeOutputConnectedToNodeInput(At, Pin, &Source);
		if (!Output || !Source)
		{
			return FString();
		}
		switch (ClassType(*Source))
		{
		case EMetasoundFrontendClassType::Input:
			return TEXT("Inputs.") + Source->Name.ToString();
		case EMetasoundFrontendClassType::VariableAccessor:
		case EMetasoundFrontendClassType::VariableDeferredAccessor:
		{
			const FMetasoundFrontendVariable* Variable = Builder.FindGraphVariableByNodeID(Source->GetID());
			return TEXT("Variables.") + (Variable ? Variable->Name.ToString() : FString()) + (ClassType(*Source) == EMetasoundFrontendClassType::VariableAccessor ? TEXT("") : TEXT(".Delayed"));
		}
		default:
			break;
		}
		if (!IsHidden(*Source))
		{
			return FString::Printf(TEXT("#%s.%s"), *Id(Source->GetID()), *Output->Name.ToString());
		}
		// The node of the variable itself has no inputs
		if (Source->Interface.Inputs.IsEmpty())
		{
			return FString();
		}
		At = Source->GetID();
		Pin = ValuePin(Source->Interface.Inputs).VertexID;
	}
	return FString();
}

TArray<const FMetasoundFrontendNode*> FClaireonMetaSoundScript::SourcesOf(const FMetasoundFrontendNode& Node) const
{
	TArray<const FMetasoundFrontendNode*> Out;
	for (const FMetasoundFrontendVertex& Input : Node.Interface.Inputs)
	{
		const FString Text = SourceText(Node.GetID(), Input.VertexID);
		FString Name;
		FString Error;
		if (Text.StartsWith(TEXT("#")) && Text.Mid(1).Split(TEXT("."), &Name, nullptr))
		{
			if (const FMetasoundFrontendNode* Source = Find(Name, Error))
			{
				Out.AddUnique(Source);
			}
		}
	}
	return Out;
}

FString FClaireonMetaSoundScript::Write() const
{
	const FMetasoundFrontendDocument& Document = Builder.GetConstDocumentChecked();
	const FMetasoundFrontendGraphClass& Root = Document.RootGraph;
	FString Out;
	if (Builder.IsPreset())
	{
		FString Parent = TEXT("None");
		for (const FMetasoundFrontendNode& Node : Graph().Nodes)
		{
			if (ClassType(Node) == EMetasoundFrontendClassType::External)
			{
				Parent = ClassText(*Builder.FindDependency(Node.ClassID));
			}
		}
		Out += FString::Printf(TEXT("Preset = %s\n"), *Parent);
	}
	// A preset has the output format of its parent
	Out += FClaireonPropertyText::Write(Asset, FString(), { TEXT("RootMetasoundDocument"), Builder.IsPreset() ? TEXT("OutputFormat") : TEXT("None") });
	for (const FMetasoundFrontendVersion& Version : Document.Interfaces)
	{
		FMetasoundFrontendInterface Interface;
		const bool bKnown = ISearchEngine::Get().FindInterfaceWithHighestVersion(Version.Name, Interface);
		const bool bFixed = bKnown && Interface.Metadata.UClassOptions.ContainsByPredicate([this](const FMetasoundFrontendInterfaceUClassOptions& Options)
		{
			return Options.ClassPath == Asset->GetClass()->GetClassPathName() && (!Options.bIsModifiable || Options.bIsDefault);
		});
		// OutputFormat of the asset sets these
		if (!bFixed && !Version.Name.ToString().StartsWith(TEXT("UE.OutputFormat.")) && !Builder.IsPreset())
		{
			Out += FString::Printf(TEXT("Interfaces += %s\n"), *Version.Name.ToString());
		}
	}

	// A new asset has these, this one does not
	for (const FMetasoundFrontendInterface& Each : ISearchEngine::Get().FindAllInterfaces())
	{
		const FName Name = Each.Metadata.Version.Name;
		const bool bDefault = Each.Metadata.UClassOptions.ContainsByPredicate([this](const FMetasoundFrontendInterfaceUClassOptions& Options) { return Options.ClassPath == Asset->GetClass()->GetClassPathName() && Options.bIsDefault; });
		if (bDefault && !Name.ToString().StartsWith(TEXT("UE.OutputFormat.")) && !Builder.IsPreset() && !Builder.IsInterfaceDeclared(Name))
		{
			Out += FString::Printf(TEXT("del Interfaces.%s\n"), *Name.ToString());
		}
	}

	TArray<FString> Inherited;
	const FMetasoundFrontendClassInterface& Interface = Root.GetDefaultInterface();
	for (const FMetasoundFrontendClassInput& Input : Interface.Inputs)
	{
		const FMetasoundFrontendLiteral* Default = Builder.GetGraphInputDefault(Input.Name);
		const TSet<FName>* Same = Builder.GetGraphInputsInheritingDefault();
		if (Builder.IsPreset() && Same && Same->Contains(Input.Name))
		{
			if (!IsFromInterface(Input.Name, true))
			{
				Inherited.Add(Input.Name.ToString() + TEXT(":") + Input.TypeName.ToString());
			}
			continue;
		}
		if (IsFromInterface(Input.Name, true))
		{
			continue;
		}
		const FString Description = Input.Metadata.GetDescription().ToString().Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT(" "));
		Out += FString::Printf(TEXT("Inputs.%s:%s%s = %s%s\n"), *Input.Name.ToString(), *Input.TypeName.ToString(), Input.AccessType == EMetasoundFrontendVertexAccessType::Value ? TEXT(" constructor") : TEXT(""),
			Default ? *LiteralText(*Default, Input.TypeName) : TEXT("Default"), Description.IsEmpty() || Builder.IsPreset() ? TEXT("") : *(TEXT(" # ") + Description));
	}
	if (!Inherited.IsEmpty())
	{
		Out += TEXT("# inherited: ") + FString::Join(Inherited, TEXT(", ")) + TEXT("\n");
	}
	if (Builder.IsPreset())
	{
		return Out;
	}
	for (const FMetasoundFrontendVariable& Variable : Graph().Variables)
	{
		Out += FString::Printf(TEXT("Variables.%s:%s = %s\n"), *Variable.Name.ToString(), *Variable.TypeName.ToString(), *LiteralText(Variable.Literal, Variable.TypeName));
	}

	TArray<const FMetasoundFrontendNode*> Order;
	TSet<FGuid> Seen;
	const auto Visit = [&](auto& Self, const FMetasoundFrontendNode* Node) -> void
	{
		bool bSeen = false;
		Seen.Add(Node->GetID(), &bSeen);
		if (bSeen || IsHidden(*Node))
		{
			return;
		}
		for (const FMetasoundFrontendNode* Source : SourcesOf(*Node))
		{
			Self(Self, Source);
		}
		Order.Add(Node);
	};
	for (const FMetasoundFrontendNode& Node : Graph().Nodes)
	{
		Visit(Visit, &Node);
	}
	// The ends of the graph stand below the nodes
	FString Ends;
	for (const FMetasoundFrontendNode* Node : Order)
	{
		const EMetasoundFrontendClassType Type = ClassType(*Node);
		if (Type != EMetasoundFrontendClassType::Output && Type != EMetasoundFrontendClassType::VariableMutator)
		{
			WriteNode(*Node, Out);
			continue;
		}
		const FMetasoundFrontendVertex& Pin = ValuePin(Node->Interface.Inputs);
		const FString Source = SourceText(Node->GetID(), Pin.VertexID);
		if (Type == EMetasoundFrontendClassType::VariableMutator)
		{
			const FMetasoundFrontendVariable* Variable = Builder.FindGraphVariableByNodeID(Node->GetID());
			Ends += Variable && !Source.IsEmpty() ? FString::Printf(TEXT("Variables.%s <- %s\n"), *Variable->Name.ToString(), *Source) : FString();
			continue;
		}
		const bool bOwn = !IsFromInterface(Node->Name, false);
		const FMetasoundFrontendLiteral* Value = Source.IsEmpty() ? Builder.GetNodeInputDefault(Node->GetID(), Pin.VertexID) : nullptr;
		if (bOwn || !Source.IsEmpty())
		{
			const FMetasoundFrontendClassOutput* Output = Builder.FindGraphOutput(Node->Name);
			const bool bConstructor = Output && Output->AccessType == EMetasoundFrontendVertexAccessType::Value;
			Ends += FString::Printf(TEXT("Outputs.%s%s%s %s %s\n"), *Node->Name.ToString(), bOwn ? *(TEXT(":") + Pin.TypeName.ToString()) : TEXT(""), bOwn && bConstructor ? TEXT(" constructor") : TEXT(""),
				Value ? TEXT("=") : TEXT("<-"), Value ? *LiteralText(*Value, Pin.TypeName) : Source.IsEmpty() ? TEXT("None") : *Source);
		}
	}
	Out += Ends;

	for (const TPair<FGuid, FMetaSoundFrontendGraphComment>& Comment : Graph().Style.Comments)
	{
		Out += FString::Printf(TEXT("Comment #%s\n  Text = \"%s\"\n"), *Id(Comment.Key), *Comment.Value.Comment.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")));
		Out += Comment.Value.Color == FLinearColor::White ? FString() : FString::Printf(TEXT("  Color = %s\n"), *Comment.Value.Color.ToString());
		const TArray<FGuid> Inside = NodesIn(Comment.Value);
		Out += Inside.IsEmpty() ? FString() : FString::Printf(TEXT("  Nodes = %s\n"), *FString::JoinBy(Inside, TEXT(", "), [](const FGuid& Each) { return TEXT("#") + Id(Each); }));
	}
	int32 Pages = 0;
	Root.IterateGraphPages([&Pages](const FMetasoundFrontendGraph&) { ++Pages; });
	if (Pages > 1)
	{
		Out += FString::Printf(TEXT("# the graph has %d pages, this is the one that is edited\n"), Pages);
	}
	return Out;
}

TArray<FGuid> FClaireonMetaSoundScript::NodesIn(const FMetaSoundFrontendGraphComment& Comment) const
{
	const FVector2D Corner(Comment.Position.X, Comment.Position.Y);
	const FBox2D Box(Corner, Corner + FVector2D(Comment.Size.X, Comment.Size.Y));
	TArray<FGuid> Out;
	for (const FMetasoundFrontendNode& Node : Graph().Nodes)
	{
		if (ClassType(Node) == EMetasoundFrontendClassType::External && Box.IsInside(Place(Node)))
		{
			Out.Add(Node.GetID());
		}
	}
	return Out;
}

FGuid FClaireonMetaSoundScript::FindComment(const FString& Name) const
{
	const FGuid* Named = Names.Find(Name);
	for (const TPair<FGuid, FMetaSoundFrontendGraphComment>& Comment : Graph().Style.Comments)
	{
		if (Id(Comment.Key) == Name || (Named && *Named == Comment.Key))
		{
			return Comment.Key;
		}
	}
	return FGuid();
}

bool FClaireonMetaSoundScript::SetNodes(const FGuid& Comment, const FString& Text, FString& OutError)
{
	TArray<FString> Parts;
	Text.ParseIntoArray(Parts, TEXT(","));
	TArray<FGuid> Nodes;
	for (FString Part : Parts)
	{
		Part.TrimStartAndEndInline();
		Part.RemoveFromStart(TEXT("#"));
		OutError = TEXT("'Nodes' takes nodes of the graph");
		const FMetasoundFrontendNode* Node = Find(Part, OutError);
		if (!Node)
		{
			return false;
		}
		Nodes.AddUnique(Node->GetID());
	}
	const TArray<FGuid> Old = NodesIn(*Builder.FindGraphComment(Comment));
	const bool bSame = Old.Num() == Nodes.Num() && !Old.ContainsByPredicate([&Nodes](const FGuid& Each) { return !Nodes.Contains(Each); });
	if (!bSame && !Nodes.IsEmpty())
	{
		Boxes.Add(Comment, Nodes);
	}
	return true;
}

void FClaireonMetaSoundScript::WriteNode(const FMetasoundFrontendNode& Node, FString& Out) const
{
	const FMetasoundFrontendClass* Class = Builder.FindDependency(Node.ClassID);
	Out += FString::Printf(TEXT("%s #%s\n"), Class ? *ClassText(*Class) : TEXT("Unknown"), *Id(Node.GetID()));
	if (!Node.Style.Display.Comment.IsEmpty())
	{
		Out += FString::Printf(TEXT("  NodeComment = \"%s\"\n"), *Node.Style.Display.Comment.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")));
	}
	if (const UScriptStruct* Struct = Node.Configuration.GetScriptStruct())
	{
		TArray<FString> Lines;
		FClaireonPropertyText::WriteStruct(Struct, Node.Configuration.GetMemory(), Asset, FString()).ParseIntoArrayLines(Lines);
		for (const FString& Line : Lines)
		{
			Out += TEXT("  Configuration.") + Line + TEXT("\n");
		}
	}
	for (const FMetasoundFrontendVertex& Input : Node.Interface.Inputs)
	{
		const FString Source = SourceText(Node.GetID(), Input.VertexID);
		if (!Source.IsEmpty())
		{
			Out += FString::Printf(TEXT("  %s <- %s\n"), *Input.Name.ToString(), *Source);
			continue;
		}
		const FMetasoundFrontendVertexLiteral* Value = Builder.FindNodeInputDefault(Node.GetID(), Input.VertexID);
		const FMetasoundFrontendLiteral* Default = Value ? Builder.GetNodeInputClassDefault(Node.GetID(), Input.VertexID) : nullptr;
		if (Value && (!Default || !Default->IsEqual(Value->Value)))
		{
			Out += FString::Printf(TEXT("  %s = %s\n"), *Input.Name.ToString(), *LiteralText(Value->Value, Input.TypeName));
		}
	}
}

bool FClaireonMetaSoundScript::Run(const FString& Script, FString& OutError)
{
	// The graph itself has an empty id
	const FGuid Root;
	const bool bOk = FClaireonTreeText::Run<FGuid>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, const FGuid* Above, FGuid& OutNode, FString& Error)
		{
			if (Above)
			{
				Error = TEXT("nodes are not nested, connect them with 'Pin <- #id.Pin'");
				return false;
			}
			return RunNode(Line, OutNode, Error);
		},
		[this](const FGuid& Node, const FString& Line, FString& Error)
		{
			return RunValue(Node, Line, Error);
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
			OutError = FString::Printf(TEXT("script line '%s <- %s': %s"), *Links[Index].Pin, *Links[Index].Source, *Error);
			return false;
		}
	}
	for (int32 Index = 0; bOk && Index < BoxLines.Num(); ++Index)
	{
		FString Error;
		if (Graph().Style.Comments.Contains(BoxLines[Index].Node) && !SetNodes(BoxLines[Index].Node, BoxLines[Index].Source, Error))
		{
			OutError = FString::Printf(TEXT("script line 'Nodes = %s': %s"), *BoxLines[Index].Source, *Error);
			return false;
		}
	}
	Builder.RemoveUnusedDependencies();
	return bOk;
}

bool FClaireonMetaSoundScript::RunNode(const FClaireonTreeText::FNodeLine& Line, FGuid& OutNode, FString& OutError)
{
	const FString Name = !Line.Id.IsEmpty() ? Line.Id : Line.Name;
	OutNode = Name.IsEmpty() ? FGuid() : FindComment(Name);
	if (OutNode.IsValid())
	{
		OutError = FString::Printf(TEXT("the name '%s' is a comment"), *Name);
		return Line.Name.IsEmpty() && (Line.Class.IsEmpty() || Line.Class == TEXT("Comment"));
	}
	FString Error;
	if (const FMetasoundFrontendNode* Node = Name.IsEmpty() ? nullptr : Find(Name, Error))
	{
		const FMetasoundFrontendClass* Class = Builder.FindDependency(Node->ClassID);
		if (!Line.Name.IsEmpty() || (!Line.Class.IsEmpty() && Class && !ClassText(*Class).Equals(Line.Class, ESearchCase::IgnoreCase)))
		{
			OutError = Line.Name.IsEmpty() ? FString::Printf(TEXT("node '#%s' is a %s, not a %s"), *Name, *ClassText(*Class), *Line.Class) : FString::Printf(TEXT("the name '%s' is taken"), *Name);
			return false;
		}
		OutNode = Node->GetID();
		return true;
	}
	if (Line.Class.IsEmpty())
	{
		OutError = Error;
		return false;
	}
	if (Builder.IsPreset())
	{
		OutError = TEXT("a preset has no graph of its own, only 'Inputs.Name = value'. 'Preset = None' makes the graph editable");
		return false;
	}

	if (Line.Class == TEXT("Comment"))
	{
		OutNode = FGuid::NewGuid();
		FMetaSoundFrontendGraphComment& Comment = Builder.FindOrAddGraphComment(OutNode);
		Comment.Color = FLinearColor::White;
		Comment.FontSize = 18;
		Comment.bColorBubble = false;
		Comment.Size = FIntVector2(400, 100);
		NewComments.Add(OutNode);
		if (!Name.IsEmpty())
		{
			Names.Add(Name, OutNode);
		}
		return true;
	}

	const FMetasoundFrontendNode* Made = nullptr;
	if (Line.Class.StartsWith(TEXT("/")))
	{
		UObject* Other = LoadObject<UObject>(nullptr, *Line.Class, nullptr, LOAD_NoWarn | LOAD_Quiet);
		const TScriptInterface<IMetaSoundDocumentInterface> Document = Other;
		FMetasoundAssetBase* OtherAsset = Document ? Metasound::IMetasoundUObjectRegistry::Get().GetObjectAsAssetBase(Other) : nullptr;
		if (!OtherAsset || Other == Asset)
		{
			OutError = FString::Printf(TEXT("'%s' is no other MetaSound"), *Line.Class);
			return false;
		}
		OtherAsset->UpdateAndRegisterForExecution();
		Made = Builder.AddGraphNode(Document->GetConstDocument().RootGraph);
	}
	else
	{
		FMetasoundFrontendClass Class;
		if (!FindClass(Line.Class, Class, OutError))
		{
			return false;
		}
		Made = Builder.AddNodeByClassName(Class.Metadata.GetClassName(), Class.Metadata.GetVersion().Major);
	}
	if (!Made)
	{
		OutError = FString::Printf(TEXT("a node of the class '%s' was not made"), *Line.Class);
		return false;
	}
	OutNode = Made->GetID();
	NewNodes.Add(OutNode);
	if (!Name.IsEmpty())
	{
		Names.Add(Name, OutNode);
	}
	return true;
}

bool FClaireonMetaSoundScript::RunValue(const FGuid& NodeId, const FString& Line, FString& OutError)
{
	FLink Link;
	if (FClaireonTreeText::IsLink(Line) && Line.Split(TEXT("<-"), &Link.Pin, &Link.Source))
	{
		if (Builder.FindGraphComment(NodeId))
		{
			OutError = TEXT("a comment has no pins, it takes 'Text', 'Color' and 'Nodes = #id, #id'");
			return false;
		}
		Link.Node = NodeId;
		Link.Pin.TrimStartAndEndInline();
		Link.Source.TrimStartAndEndInline();
		// A new output or variable has its type here
		if (!NodeId.IsValid() && !RunMember(Link.Pin, OutError))
		{
			return false;
		}
		Links.Add(Link);
		return true;
	}
	++ValuesSet;
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Name = Line.Mid(bDelete ? 4 : 0).TrimStart();
	FString Value;
	Name.Split(TEXT("="), &Name, &Value);
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	if (!NodeId.IsValid())
	{
		if (Name == TEXT("Preset"))
		{
			if (Value == TEXT("None"))
			{
				return !Builder.IsPreset() || Builder.ConvertFromPreset();
			}
			UObject* Parent = LoadObject<UObject>(nullptr, *Value, nullptr, LOAD_NoWarn | LOAD_Quiet);
			const TScriptInterface<IMetaSoundDocumentInterface> Document = Parent;
			FMetasoundAssetBase* ParentAsset = Document && Parent != Asset && Parent->GetClass() == Asset->GetClass() ? Metasound::IMetasoundUObjectRegistry::Get().GetObjectAsAssetBase(Parent) : nullptr;
			if (!ParentAsset)
			{
				OutError = FString::Printf(TEXT("'%s' is no other %s"), *Value, *Asset->GetClass()->GetName());
				return false;
			}
			for (const FMetasoundFrontendNode& Node : Graph().Nodes)
			{
				if (Builder.IsPreset() && ClassType(Node) == EMetasoundFrontendClassType::External && ClassText(*Builder.FindDependency(Node.ClassID)) == Parent->GetPackage()->GetName())
				{
					return true;
				}
			}
			ParentAsset->UpdateAndRegisterForExecution();
			OutError = TEXT("the preset was not made");
			return Builder.ConvertToPreset(IDocumentBuilderRegistry::GetChecked().FindOrBeginBuilding(Document));
		}
		if (Name.StartsWith(TEXT("Inputs.")) || Name.StartsWith(TEXT("Outputs.")) || Name.StartsWith(TEXT("Variables.")) || Name.StartsWith(TEXT("Interfaces")))
		{
			return RunMember(Line, OutError);
		}
		if (Name == TEXT("OutputFormat") && Builder.IsPreset())
		{
			OutError = TEXT("a preset has the output format of its parent");
			return false;
		}
		return FClaireonPropertyText::Apply(Asset, Line, OutError);
	}

	if (Builder.FindGraphComment(NodeId))
	{
		FMetaSoundFrontendGraphComment& Comment = Builder.FindOrAddGraphComment(NodeId);
		if (Name == TEXT("Nodes") && !bDelete)
		{
			BoxLines.Add({ NodeId, Name, Value });
			return true;
		}
		if (Name == TEXT("Text") && !bDelete)
		{
			Comment.Comment = Value.TrimQuotes().Replace(TEXT("\\n"), TEXT("\n"));
			return true;
		}
		OutError = FString::Printf(TEXT("'%s' is not expected here, a comment takes 'Text', 'Color = (R=1,G=1,B=1,A=1)' and 'Nodes = #id, #id'"), *Line);
		return Name == TEXT("Color") && !bDelete && Comment.Color.InitFromString(Value);
	}

	const FMetasoundFrontendNode* Node = Builder.FindNode(NodeId);
	if (Name == TEXT("NodeComment"))
	{
		const FString Comment = Value.TrimQuotes().Replace(TEXT("\\n"), TEXT("\n"));
		Builder.SetNodeCommentVisible(NodeId, !Comment.IsEmpty());
		return Builder.SetNodeComment(NodeId, FString(Comment));
	}
	if (Name.StartsWith(TEXT("Configuration.")))
	{
		if (!Node->Configuration.IsValid())
		{
			OutError = FString::Printf(TEXT("node '#%s' has no configuration"), *Id(NodeId));
			return false;
		}
		UClaireonTableRow* Holder = NewObject<UClaireonTableRow>(GetTransientPackage());
		Holder->Row.InitializeAs(Node->Configuration.GetScriptStruct(), Node->Configuration.GetMemory());
		FString Member = Line.Mid(bDelete ? 4 : 0).TrimStart();
		Member.RemoveFromStart(TEXT("Configuration."));
		if (!FClaireonPropertyText::Apply(Holder, (bDelete ? TEXT("del Row.") : TEXT("Row.")) + Member, OutError))
		{
			return false;
		}
		TInstancedStruct<FMetaSoundFrontendNodeConfiguration> Configuration;
		Configuration.InitializeAsScriptStruct(Holder->Row.GetScriptStruct(), Holder->Row.GetMemory());
		// The result says if the pins changed
		Builder.SetNodeConfiguration(NodeId, MoveTemp(Configuration));
		return true;
	}
	const FMetasoundFrontendVertex* Pin = FindPin(Node->Interface.Inputs, Name);
	if (!Pin)
	{
		OutError = FString::Printf(TEXT("pin '%s' not found on '#%s'. Inputs: %s"), *Name, *Id(NodeId), *PinNames(Node->Interface.Inputs));
		return false;
	}
	const FGuid Vertex = Pin->VertexID;
	if (bDelete)
	{
		Builder.RemoveNodeInputDefault(NodeId, Vertex);
		return true;
	}
	FMetasoundFrontendLiteral Literal;
	return ParseLiteral(Value, Pin->TypeName, Literal, OutError) && Builder.SetNodeInputDefault(NodeId, Vertex, Literal);
}

bool FClaireonMetaSoundScript::AddMember(const FString& Kind, const FName Name, FName Type, FString& OutError)
{
	FString TypeText = Type.ToString();
	const bool bConstructor = TypeText.RemoveFromEnd(TEXT(" constructor"));
	Type = FName(*TypeText.TrimEnd());
	const IDataTypeRegistry& Types = IDataTypeRegistry::Get();
	if (Name.IsNone() || Type.IsNone() || !Types.IsRegistered(Type))
	{
		TArray<FName> All;
		Types.GetRegisteredDataTypeNames(All);
		// Variables and arrays of other types repeat the plain ones
		All.RemoveAll([](const FName Each) { return Each.ToString().Contains(TEXT(":")); });
		// Any of them with ':Array' is a list
		OutError = Type.IsNone() ? FString::Printf(TEXT("'%s%s' not found, a new one needs a type, like '%sGain:Float'"), *Kind, *Name.ToString(), *Kind)
			: FString::Printf(TEXT("'%s' is no type. Types: %s"), *Type.ToString(), *(FString::JoinBy(All, TEXT(", "), [](const FName Each) { return Each.ToString(); }) + TEXT(", lists end with ':Array'")));
		return false;
	}
	FMetasoundFrontendLiteral Default;
	Default.SetFromLiteral(Types.CreateDefaultLiteral(Type));
	OutError = FString::Printf(TEXT("'%s%s' was not added"), *Kind, *Name.ToString());
	if (Kind == TEXT("Variables."))
	{
		return Builder.AddGraphVariable(Name, Type, &Default) != nullptr;
	}
	FDocumentIDGenerator& Ids = FDocumentIDGenerator::Get();
	const FMetasoundFrontendDocument& Document = Builder.GetConstDocumentChecked();
	const EMetasoundFrontendVertexAccessType Access = bConstructor ? EMetasoundFrontendVertexAccessType::Value : EMetasoundFrontendVertexAccessType::Reference;
	if (Kind == TEXT("Inputs."))
	{
		FMetasoundFrontendClassInput Input;
		Input.Name = Name;
		Input.TypeName = Type;
		Input.NodeID = Ids.CreateNodeID(Document);
		Input.VertexID = Ids.CreateVertexID(Document);
		Input.AccessType = Access;
		Input.InitDefault(Default);
		return Builder.AddGraphInput(MoveTemp(Input)) != nullptr;
	}
	FMetasoundFrontendClassOutput Output;
	Output.Name = Name;
	Output.TypeName = Type;
	Output.NodeID = Ids.CreateNodeID(Document);
	Output.VertexID = Ids.CreateVertexID(Document);
	Output.AccessType = Access;
	const FMetasoundFrontendNode* Node = Builder.AddGraphOutput(MoveTemp(Output));
	if (Node)
	{
		NewNodes.Add(Node->GetID());
	}
	return Node != nullptr;
}

bool FClaireonMetaSoundScript::RunMember(const FString& Line, FString& OutError)
{
	const bool bDelete = Line.StartsWith(TEXT("del "));
	FString Name = Line.Mid(bDelete ? 4 : 0).TrimStart();
	FString Value;
	const bool bValue = Name.Split(TEXT("="), &Name, &Value);
	const bool bAdd = Name.TrimEnd().EndsWith(TEXT("+"));
	Name.RemoveFromEnd(TEXT("+"));
	Name.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	if (Name.StartsWith(TEXT("Interfaces")))
	{
		const FString Interface = bDelete ? Name.Mid(11) : Value;
		if (!bDelete && !bAdd)
		{
			OutError = TEXT("write 'Interfaces += Name' or 'del Interfaces.Name'");
			return false;
		}
		TArray<FString> All;
		for (const FMetasoundFrontendInterface& Each : ISearchEngine::Get().FindAllInterfaces())
		{
			All.Add(Each.Metadata.Version.Name.ToString());
		}
		OutError = FString::Printf(TEXT("the interface '%s' was not changed. Interfaces: %s"), *Interface, *FString::Join(All, TEXT(", ")));
		return All.Contains(Interface) && (bDelete ? !Builder.IsInterfaceDeclared(FName(*Interface)) || Builder.RemoveInterface(FName(*Interface)) : Builder.IsInterfaceDeclared(FName(*Interface)) || Builder.AddInterface(FName(*Interface)));
	}

	FString Kind;
	for (const TCHAR* Each : { TEXT("Inputs."), TEXT("Outputs."), TEXT("Variables.") })
	{
		if (Name.RemoveFromStart(Each))
		{
			Kind = Each;
			break;
		}
	}
	// Names of interfaces have a ':' too
	FString Type;
	if (FindMember(Kind, Name).IsNone())
	{
		SplitType(Name, Type);
	}
	const bool bExists = !FindMember(Kind, Name).IsNone();
	const FName Member = bExists ? FindMember(Kind, Name) : FName(*Name);
	if (Kind.IsEmpty() || (bDelete && !bExists))
	{
		OutError = Kind.IsEmpty() ? FString::Printf(TEXT("'%s' is not expected here, a link of the graph starts with 'Outputs.Name' or 'Variables.Name'"), *Line) : FString::Printf(TEXT("'%s%s' not found"), *Kind, *Name);
		return false;
	}
	if (bDelete)
	{
		if (Builder.IsPreset())
		{
			OutError = FString::Printf(TEXT("'%s%s' was not reset"), *Kind, *Name);
			return Kind == TEXT("Inputs.") && Builder.SetGraphInputInheritsDefault(Member, true, true);
		}
		if (Kind != TEXT("Variables.") && IsFromInterface(Member, Kind == TEXT("Inputs.")))
		{
			OutError = FString::Printf(TEXT("'%s%s' belongs to an interface, remove that with 'del Interfaces.Name'"), *Kind, *Name);
			return false;
		}
		OutError = FString::Printf(TEXT("'%s%s' was not deleted"), *Kind, *Name);
		return Kind == TEXT("Inputs.") ? Builder.RemoveGraphInput(Member) : Kind == TEXT("Outputs.") ? Builder.RemoveGraphOutput(Member) : Builder.RemoveGraphVariable(Member);
	}
	if (!bExists)
	{
		if (Builder.IsPreset())
		{
			OutError = FString::Printf(TEXT("the preset has no '%s%s'"), *Kind, *Name);
			return false;
		}
		if (!AddMember(Kind, Member, FName(*Type), OutError))
		{
			return false;
		}
	}
	const FMetasoundFrontendClassInput* Input = Kind == TEXT("Inputs.") ? Builder.FindGraphInput(Member) : nullptr;
	const FMetasoundFrontendClassOutput* Output = Kind == TEXT("Outputs.") ? Builder.FindGraphOutput(Member) : nullptr;
	const FMetasoundFrontendVariable* Variable = Kind == TEXT("Variables.") ? Builder.FindGraphVariable(Member) : nullptr;
	const FName Current = Input ? Input->TypeName : Output ? Output->TypeName : Variable->TypeName;
	Type.RemoveFromEnd(TEXT(" constructor"));
	if (!Type.IsEmpty() && FName(*Type.TrimEnd()) != Current)
	{
		OutError = FString::Printf(TEXT("'%s%s' is %s. To change the type, remove it first: 'del %s%s'"), *Kind, *Name, *Current.ToString(), *Kind, *Name);
		return false;
	}
	if (!bValue)
	{
		return true;
	}
	FMetasoundFrontendLiteral Literal;
	if (!ParseLiteral(Value, Current, Literal, OutError))
	{
		return false;
	}
	OutError = FString::Printf(TEXT("'%s%s' was not set"), *Kind, *Name);
	if (Input)
	{
		return Builder.SetGraphInputDefault(Member, Literal);
	}
	if (Variable)
	{
		return Builder.SetGraphVariableDefault(Member, Literal);
	}
	const FMetasoundFrontendNode* Node = Builder.FindGraphOutputNode(Member);
	return Node && Builder.SetNodeInputDefault(FGuid(Node->GetID()), FGuid(ValuePin(Node->Interface.Inputs).VertexID), Literal);
}

bool FClaireonMetaSoundScript::FindSource(const FString& Text, const FGuid& User, FMetasoundFrontendVertexHandle& Out, FString& OutError)
{
	const auto Feeds = [this, &User](const FMetasoundFrontendNode& Node)
	{
		return Graph().Edges.ContainsByPredicate([&](const FMetasoundFrontendEdge& Edge) { return Edge.FromNodeID == Node.GetID() && Edge.FromVertexID == ValuePin(Node.Interface.Outputs).VertexID && Edge.ToNodeID == User; });
	};
	const auto IsFree = [this](const FMetasoundFrontendNode& Node)
	{
		return !Graph().Edges.ContainsByPredicate([&](const FMetasoundFrontendEdge& Edge) { return Edge.FromNodeID == Node.GetID() && Edge.FromVertexID == ValuePin(Node.Interface.Outputs).VertexID; });
	};
	const FMetasoundFrontendNode* Node = nullptr;
	FString Name = Text;
	if (Name.RemoveFromStart(TEXT("Inputs.")))
	{
		const FName Input = FindMember(TEXT("Inputs."), Name);
		if (Input.IsNone())
		{
			OutError = FString::Printf(TEXT("'%s' not found, a new input needs a line like '%s:Float = 1'"), *Text, *Text);
			return false;
		}
		for (const bool bFree : { false, true })
		{
			for (const FMetasoundFrontendNode* Each : Node ? TArray<const FMetasoundFrontendNode*>() : Builder.GetGraphInputTemplateNodes(Input))
			{
				Node = bFree ? (IsFree(*Each) ? Each : Node) : (Feeds(*Each) ? Each : Node);
			}
			if (Node && bFree)
			{
				NewNodes.AddUnique(Node->GetID());
			}
		}
		if (!Node)
		{
			Node = FInputNodeTemplate::CreateNode(Builder, Input);
			NewNodes.Add(Node ? Node->GetID() : FGuid());
		}
	}
	else if (Name.RemoveFromStart(TEXT("Variables.")))
	{
		const bool bDelayed = FindMember(TEXT("Variables."), Name).IsNone() && Name.RemoveFromEnd(TEXT(".Delayed"));
		const FName Member = FindMember(TEXT("Variables."), Name);
		const FMetasoundFrontendVariable* Variable = Member.IsNone() ? nullptr : Builder.FindGraphVariable(Member);
		if (!Variable)
		{
			OutError = FString::Printf(TEXT("'%s' not found, a new variable needs a line like 'Variables.%s:Float = 1'"), *Text, *Name);
			return false;
		}
		for (const FGuid& Each : bDelayed ? Variable->DeferredAccessorNodeIDs : Variable->AccessorNodeIDs)
		{
			const FMetasoundFrontendNode* Accessor = Builder.FindNode(Each);
			Node = Accessor && Feeds(*Accessor) ? Accessor : Node;
		}
		if (!Node)
		{
			Node = bDelayed ? Builder.AddGraphVariableDeferredAccessorNode(Member) : Builder.AddGraphVariableAccessorNode(Member);
			NewNodes.Add(Node ? Node->GetID() : FGuid());
		}
	}
	else if (Name.RemoveFromStart(TEXT("#")))
	{
		FString Label;
		Name.Split(TEXT("."), &Name, &Label);
		Node = Find(Name, OutError);
		if (!Node)
		{
			return false;
		}
		const FMetasoundFrontendVertex* Pin = FindPin(Node->Interface.Outputs, Label);
		Pin = !Pin && Label.IsEmpty() && Node->Interface.Outputs.Num() == 1 ? &Node->Interface.Outputs[0] : Pin;
		if (!Pin)
		{
			OutError = FString::Printf(TEXT("pin '%s' not found on '#%s'. Outputs: %s"), *Label, *Name, *PinNames(Node->Interface.Outputs));
			return false;
		}
		Out = FMetasoundFrontendVertexHandle{ Node->GetID(), Pin->VertexID };
		return true;
	}
	if (!Node || Node->Interface.Outputs.IsEmpty())
	{
		OutError = FString::Printf(TEXT("'%s' is no source, write '#id.Pin', 'Inputs.Name', 'Variables.Name' or 'None'"), *Text);
		return false;
	}
	Out = FMetasoundFrontendVertexHandle{ Node->GetID(), ValuePin(Node->Interface.Outputs).VertexID };
	return true;
}

bool FClaireonMetaSoundScript::RunLink(const FLink& Link, FString& OutError)
{
	FMetasoundFrontendVertexHandle Target;
	FString Name = Link.Pin;
	if (Link.Node.IsValid())
	{
		const FMetasoundFrontendNode* Node = Builder.FindNode(Link.Node);
		// The script can remove a node after a line of it
		if (!Node)
		{
			return true;
		}
		const FMetasoundFrontendVertex* Pin = FindPin(Node->Interface.Inputs, Name);
		if (!Pin)
		{
			OutError = FString::Printf(TEXT("pin '%s' not found on '#%s'. Inputs: %s"), *Name, *Id(Link.Node), *PinNames(Node->Interface.Inputs));
			return false;
		}
		Target = FMetasoundFrontendVertexHandle{ Link.Node, Pin->VertexID };
	}
	else
	{
		const bool bOutput = Name.RemoveFromStart(TEXT("Outputs."));
		if (!bOutput && !Name.RemoveFromStart(TEXT("Variables.")))
		{
			OutError = TEXT("a link of the graph goes to 'Outputs.Name' or 'Variables.Name', a link of a node is indented under it");
			return false;
		}
		const FString Kind = bOutput ? TEXT("Outputs.") : TEXT("Variables.");
		if (FindMember(Kind, Name).IsNone())
		{
			FString Type;
			SplitType(Name, Type);
		}
		const FName Member = FindMember(Kind, Name);
		const FMetasoundFrontendNode* Node = nullptr;
		if (bOutput)
		{
			Node = Builder.FindGraphOutputNode(Member);
		}
		else if (const FMetasoundFrontendVariable* Variable = Builder.FindGraphVariable(Member))
		{
			Node = Builder.FindNode(Variable->MutatorNodeID);
			if (!Node && Link.Source != TEXT("None"))
			{
				Node = Builder.AddGraphVariableMutatorNode(Member);
				NewNodes.Add(Node ? Node->GetID() : FGuid());
			}
			else if (!Node)
			{
				return true;
			}
		}
		if (!Node)
		{
			OutError = FString::Printf(TEXT("'%s' not found"), *Link.Pin);
			return false;
		}
		Target = FMetasoundFrontendVertexHandle{ Node->GetID(), ValuePin(Node->Interface.Inputs).VertexID };
	}
	++LinksMade;

	const FMetasoundFrontendNode* Old = nullptr;
	Builder.FindNodeOutputConnectedToNodeInput(Target.NodeID, Target.VertexID, &Old);
	const FGuid OldNode = Old ? Old->GetID() : FGuid();
	FString Current = SourceText(Target.NodeID, Target.VertexID);
	FString Wanted = Link.Source;
	if (Wanted == TEXT("None"))
	{
		if (Old)
		{
			Builder.RemoveEdgeToNodeInput(Target.NodeID, Target.VertexID);
			RemoveUnused(OldNode);
		}
		return true;
	}
	if (Wanted.StartsWith(TEXT("#")))
	{
		FMetasoundFrontendVertexHandle Source;
		if (!FindSource(Wanted, Target.NodeID, Source, OutError))
		{
			return false;
		}
		Wanted = FString::Printf(TEXT("#%s.%s"), *Id(Source.NodeID), *Builder.FindNodeOutput(Source.NodeID, Source.VertexID)->Name.ToString());
		TArray<const FMetasoundFrontendNode*> Behind = { Builder.FindNode(Source.NodeID) };
		for (int32 Index = 0; Index < Behind.Num(); ++Index)
		{
			if (Behind[Index]->GetID() == Target.NodeID)
			{
				OutError = FString::Printf(TEXT("cannot connect: '#%s' already feeds '#%s', that makes a loop. A variable with '.Delayed' can close it"), *Id(Target.NodeID), *Id(Source.NodeID));
				return false;
			}
			for (const FMetasoundFrontendNode* Next : SourcesOf(*Behind[Index]))
			{
				Behind.AddUnique(Next);
			}
		}
	}
	if (Current.TrimEnd().Equals(Wanted.TrimEnd(), ESearchCase::IgnoreCase))
	{
		return true;
	}
	FMetasoundFrontendVertexHandle Source;
	if (!FindSource(Wanted, Target.NodeID, Source, OutError))
	{
		return false;
	}
	FMetasoundFrontendEdge Edge{ Source.NodeID, Source.VertexID, Target.NodeID, Target.VertexID };
	const EInvalidEdgeReason Reason = Builder.IsValidEdge(Edge);
	if (Reason != EInvalidEdgeReason::None)
	{
		const FMetasoundFrontendVertex* From = Builder.FindNodeOutput(Source.NodeID, Source.VertexID);
		const FMetasoundFrontendVertex* To = Builder.FindNodeInput(Target.NodeID, Target.VertexID);
		OutError = Reason == EInvalidEdgeReason::MismatchedAccessType
			? FString::Printf(TEXT("cannot connect '%s' to '%s', one of them is read only when the sound starts (constructor)"), *Wanted, *Link.Pin)
			: FString::Printf(TEXT("cannot connect '%s' (%s) to '%s' (%s)"), *Wanted, From ? *From->TypeName.ToString() : TEXT(""), *Link.Pin, To ? *To->TypeName.ToString() : TEXT(""));
		RemoveUnused(Source.NodeID);
		return false;
	}
	if (OldNode.IsValid())
	{
		Builder.RemoveEdgeToNodeInput(Target.NodeID, Target.VertexID);
	}
	Builder.AddEdge(MoveTemp(Edge));
	RemoveUnused(OldNode);
	return true;
}

void FClaireonMetaSoundScript::RemoveUnused(FGuid NodeId)
{
	for (const FMetasoundFrontendNode* Node = Builder.FindNode(NodeId); Node; Node = Builder.FindNode(NodeId))
	{
		const EMetasoundFrontendClassType Type = ClassType(*Node);
		if (!IsHidden(*Node) || Type == EMetasoundFrontendClassType::Input || Type == EMetasoundFrontendClassType::Variable
			|| Graph().Edges.ContainsByPredicate([Node](const FMetasoundFrontendEdge& Edge) { return Edge.FromNodeID == Node->GetID() && Edge.FromVertexID == ValuePin(Node->Interface.Outputs).VertexID; }))
		{
			return;
		}
		const FMetasoundFrontendNode* Source = nullptr;
		if (!Node->Interface.Inputs.IsEmpty())
		{
			Builder.FindNodeOutputConnectedToNodeInput(NodeId, ValuePin(Node->Interface.Inputs).VertexID, &Source);
		}
		const FGuid Next = Source ? Source->GetID() : FGuid();
		Builder.RemoveNode(NodeId);
		NewNodes.Remove(NodeId);
		NodeId = Next;
	}
}

bool FClaireonMetaSoundScript::Remove(const FString& Name, FString& OutError)
{
	const FGuid Comment = FindComment(Name);
	if (Comment.IsValid())
	{
		NewComments.Remove(Comment);
		++Removed;
		return Builder.RemoveGraphComment(Comment);
	}
	const FMetasoundFrontendNode* Node = Find(Name, OutError);
	if (!Node)
	{
		return false;
	}
	const EMetasoundFrontendClassType Type = ClassType(*Node);
	if (Type != EMetasoundFrontendClassType::External && Type != EMetasoundFrontendClassType::Template)
	{
		OutError = FString::Printf(TEXT("'#%s' is an input, output or variable, write 'del Inputs.Name'"), *Name);
		return false;
	}
	if (Builder.IsPreset())
	{
		OutError = TEXT("a preset has no graph of its own, 'Preset = None' makes it editable");
		return false;
	}
	const FGuid NodeId = Node->GetID();
	TArray<FGuid> Sources;
	for (const FMetasoundFrontendEdge& Edge : Graph().Edges)
	{
		if (Edge.ToNodeID == NodeId)
		{
			Sources.AddUnique(Edge.FromNodeID);
		}
	}
	Builder.RemoveNode(NodeId);
	for (const FGuid& Source : Sources)
	{
		RemoveUnused(Source);
	}
	NewNodes.Remove(NodeId);
	++Removed;
	return true;
}

void FClaireonMetaSoundScript::PlaceNew()
{
	NewNodes.RemoveAll([this](const FGuid& Each) { return !Builder.FindNode(Each); });
	TArray<FGuid> Loose = NewNodes;
	const auto IsShown = [this](const FMetasoundFrontendNode& Node)
	{
		// The node of an input or variable itself is not in the editor
		return ClassType(Node) != EMetasoundFrontendClassType::Input && ClassType(Node) != EMetasoundFrontendClassType::Variable;
	};
	for (const FMetasoundFrontendNode& Node : Graph().Nodes)
	{
		// Outputs that came with an interface have no place yet
		if (Node.Style.Display.Locations.IsEmpty() && IsShown(Node))
		{
			Loose.AddUnique(Node.GetID());
		}
	}
	const auto Size = [this](const FMetasoundFrontendNode& Node)
	{
		return IsHidden(Node) ? FVector2D(180, 50) : FVector2D(260, 70 + 26 * FMath::Max(Node.Interface.Inputs.Num(), Node.Interface.Outputs.Num()));
	};
	// A box follows its nodes when they make room
	TMap<FGuid, FVector2D> Before;
	TMap<FGuid, TArray<FGuid>> Groups = Boxes;
	for (const TPair<FGuid, FMetaSoundFrontendGraphComment>& Comment : Graph().Style.Comments)
	{
		if (!Boxes.Contains(Comment.Key))
		{
			Groups.Add(Comment.Key, NodesIn(Comment.Value));
		}
	}
	for (const FMetasoundFrontendNode& Node : Graph().Nodes)
	{
		Before.Add(Node.GetID(), Place(Node));
	}
	TArray<FGuid> Placed;
	for (const FMetasoundFrontendNode& Node : Graph().Nodes)
	{
		if (!Loose.Contains(Node.GetID()) && IsShown(Node))
		{
			Placed.Add(Node.GetID());
		}
	}
	const auto PutDown = [&](const FGuid& NodeId, FVector2D At)
	{
		const FVector2D Mine = Size(*Builder.FindNode(NodeId));
		for (bool bMoved = true; bMoved;)
		{
			bMoved = false;
			for (const FGuid& Other : Placed)
			{
				const FMetasoundFrontendNode& Node = *Builder.FindNode(Other);
				const FVector2D Corner = Place(Node);
				const FVector2D Taken = Size(Node);
				if (At.X < Corner.X + Taken.X + 20 && Corner.X < At.X + Mine.X + 20 && At.Y < Corner.Y + Taken.Y + 20 && Corner.Y < At.Y + Mine.Y + 20)
				{
					At.Y = Corner.Y + Taken.Y + 20;
					bMoved = true;
				}
			}
		}
		Builder.SetNodeLocation(NodeId, At);
		Placed.Add(NodeId);
	};

	TArray<FGuid> Order;
	TSet<FGuid> Seen;
	const auto Visit = [&](auto& Self, const FMetasoundFrontendNode* Node) -> void
	{
		bool bSeen = false;
		Seen.Add(Node->GetID(), &bSeen);
		for (const FMetasoundFrontendNode* Source : bSeen ? TArray<const FMetasoundFrontendNode*>() : SourcesOf(*Node))
		{
			Self(Self, Source);
		}
		if (!bSeen && Loose.Contains(Node->GetID()) && !IsHidden(*Node))
		{
			Order.Add(Node->GetID());
		}
	};
	for (const FGuid& Each : Loose)
	{
		Visit(Visit, Builder.FindNode(Each));
	}
	const auto UsersOf = [this, &Placed](const FGuid& NodeId)
	{
		TArray<FGuid> Users;
		for (const FGuid& Each : Placed)
		{
			if (SourcesOf(*Builder.FindNode(Each)).ContainsByPredicate([&NodeId](const FMetasoundFrontendNode* Source) { return Source->GetID() == NodeId; }))
			{
				Users.Add(Each);
			}
		}
		return Users;
	};
	for (const FGuid& Each : Order)
	{
		TOptional<FVector2D> At;
		for (const FMetasoundFrontendNode* Source : SourcesOf(*Builder.FindNode(Each)))
		{
			const FVector2D Right = Place(*Source) + FVector2D(Size(*Source).X + 100, 0);
			At = At ? FVector2D(FMath::Max(At->X, Right.X), At->Y) : Right;
		}
		TArray<FGuid> Behind = UsersOf(Each);
		if (!At && !Behind.IsEmpty())
		{
			At = Place(*Builder.FindNode(Behind[0])) - FVector2D(360, 0);
		}
		PutDown(Each, At.Get(FVector2D::ZeroVector));

		// What it feeds makes room to the right
		double Shift = 0;
		for (const FGuid& User : Behind)
		{
			Shift = FMath::Max(Shift, Place(*Builder.FindNode(Each)).X + 360 - Place(*Builder.FindNode(User)).X);
		}
		for (int32 Index = 0; Shift > 0 && Index < Behind.Num(); ++Index)
		{
			const FGuid Moved = Behind[Index];
			Builder.SetNodeLocation(Moved, Place(*Builder.FindNode(Moved)) + FVector2D(Shift, 0));
			for (const FGuid& User : UsersOf(Moved))
			{
				if (User != Each)
				{
					Behind.AddUnique(User);
				}
			}
		}
	}

	// Inputs and variables stand left of the pin they feed
	for (const FGuid& Each : Loose)
	{
		if (Placed.Contains(Each))
		{
			continue;
		}
		const FMetasoundFrontendEdge* Edge = Graph().Edges.FindByPredicate([&Each, this](const FMetasoundFrontendEdge& Other)
		{
			return Other.FromNodeID == Each && Other.FromVertexID == ValuePin(Builder.FindNode(Each)->Interface.Outputs).VertexID;
		});
		const FMetasoundFrontendNode* User = Edge ? Builder.FindNode(Edge->ToNodeID) : nullptr;
		const int32 Pin = User ? User->Interface.Inputs.IndexOfByPredicate([Edge](const FMetasoundFrontendVertex& Input) { return Input.VertexID == Edge->ToVertexID; }) : 0;
		PutDown(Each, User ? Place(*User) + FVector2D(-220, 26 * Pin) : FVector2D::ZeroVector);
	}

	// The shown inputs and variables that feed only these nodes belong to them
	const auto WithInputs = [&](TArray<FGuid> Nodes)
	{
		for (const FGuid& Each : Placed)
		{
			const auto IsUse = [&Each](const FMetasoundFrontendEdge& Edge) { return Edge.FromNodeID == Each; };
			const auto IsUseOutside = [&](const FMetasoundFrontendEdge& Edge) { return Edge.FromNodeID == Each && !Nodes.Contains(Edge.ToNodeID); };
			if (IsHidden(*Builder.FindNode(Each)) && Graph().Edges.ContainsByPredicate(IsUse) && !Graph().Edges.ContainsByPredicate(IsUseOutside))
			{
				Nodes.AddUnique(Each);
			}
		}
		return Nodes;
	};
	const auto BoxOf = [&](const TArray<FGuid>& Nodes, int32 Title)
	{
		FBox2D Box(ForceInit);
		for (const FGuid& Each : Nodes)
		{
			const FMetasoundFrontendNode& Node = *Builder.FindNode(Each);
			Box += FBox2D(Place(Node), Place(Node) + Size(Node));
		}
		return FBox2D(Box.Min - FVector2D(15, 15 + Title), Box.Max + FVector2D(15, 15));
	};
	Groups.ValueSort([](const TArray<FGuid>& Left, const TArray<FGuid>& Right) { return Left.Num() < Right.Num(); });
	for (const TPair<FGuid, TArray<FGuid>>& Group : Groups)
	{
		// New nodes move down until no other node is in their box
		const bool bNew = !Group.Value.ContainsByPredicate([this](const FGuid& Each) { return !NewNodes.Contains(Each); });
		const TArray<FGuid> Nodes = WithInputs(Group.Value);
		const int32 Title = Builder.FindGraphComment(Group.Key)->FontSize * 2;
		for (bool bMoved = bNew && Boxes.Contains(Group.Key); bMoved;)
		{
			bMoved = false;
			for (const FGuid& Other : Placed)
			{
				const FMetasoundFrontendNode& Node = *Builder.FindNode(Other);
				const FBox2D Box = BoxOf(Nodes, Title);
				const FBox2D Taken(Place(Node), Place(Node) + Size(Node));
				if (Nodes.Contains(Other) || !Box.Intersect(Taken))
				{
					continue;
				}
				bMoved = true;
				for (const FGuid& Each : Nodes)
				{
					Builder.SetNodeLocation(Each, Place(*Builder.FindNode(Each)) + FVector2D(0, Taken.Max.Y + 20 - Box.Min.Y));
				}
			}
		}
	}
	for (const TPair<FGuid, TArray<FGuid>>& Group : Groups)
	{
		const bool bMoved = Group.Value.ContainsByPredicate([&](const FGuid& Each) { return Before.FindRef(Each) != Place(*Builder.FindNode(Each)); });
		if (!Group.Value.IsEmpty() && (bMoved || Boxes.Contains(Group.Key)))
		{
			FMetaSoundFrontendGraphComment& Comment = Builder.FindOrAddGraphComment(Group.Key);
			const FBox2D Box = BoxOf(WithInputs(Group.Value), Comment.FontSize * 2);
			Comment.Position = Box.Min;
			Comment.Size = Box.GetSize();
		}
	}
}

FString FClaireonMetaSoundScript::Report() const
{
	TArray<FString> Made;
	for (const FGuid& Each : NewNodes)
	{
		const FMetasoundFrontendNode* Node = Builder.FindNode(Each);
		if (Node && ClassType(*Node) == EMetasoundFrontendClassType::External)
		{
			const FString* Name = Names.FindKey(Each);
			Made.Add((Name ? *Name + TEXT(" = ") : FString()) + TEXT("#") + Id(Each));
		}
	}
	FString Out = FString::Printf(TEXT("%d node(s) added, %d value(s) set, %d link(s), %d removed"), Made.Num(), ValuesSet, LinksMade, Removed);
	Out += Made.IsEmpty() ? FString() : TEXT("\nnew: ") + FString::Join(Made, TEXT(", "));
	return NewComments.IsEmpty() ? Out : Out + TEXT("\nnew comments: ") + FString::JoinBy(NewComments, TEXT(", "), [](const FGuid& Each) { return TEXT("#") + Id(Each); });
}
