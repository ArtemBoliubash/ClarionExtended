// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonChooserText.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonPropertyUtils.h"
#include "Chooser.h"
#include "ChooserPropertyAccess.h"
#include "EnumColumn.h"
#include "FloatRangeColumn.h"
#include "GameplayTagContainer.h"
#include "GameplayTagsManager.h"
#include "IChooserColumn.h"
#include "MultiEnumColumn.h"
#include "ObjectChooser_Asset.h"
#include "ObjectChooser_Class.h"
#include "OutputEnumColumn.h"
#include "OutputObjectColumn.h"
#include "OutputStructColumn.h"
#include "UObject/StructOnScope.h"
#include "UObject/UnrealType.h"

TArray<UChooserTable*> FClaireonChooserText::Nested(const UChooserTable* Root)
{
	TArray<UChooserTable*> Out;
	for (UObject* Object : Root->NestedObjects)
	{
		// The chooser itself can be in its own list
		UChooserTable* Table = Cast<UChooserTable>(Object);
		if (Table && Table != Root)
		{
			Out.Add(Table);
		}
	}
	return Out;
}

UChooserTable* FClaireonChooserText::FindNested(const UChooserTable* Root, const FString& Name)
{
	for (UChooserTable* Table : Nested(Root))
	{
		if (Table->GetName().Equals(Name, ESearchCase::IgnoreCase))
		{
			return Table;
		}
	}
	return nullptr;
}

FString FClaireonChooserText::ColumnType(const UScriptStruct* Struct)
{
	FString Name = Struct->GetName();
	Name.RemoveFromEnd(TEXT("Column"));
	return Name;
}

FChooserPropertyBinding* FClaireonChooserText::BindingOf(const FInstancedStruct& Column)
{
	FChooserParameterBase* Input = Column.IsValid() ? const_cast<FInstancedStruct&>(Column).GetMutable<FChooserColumnBase>().GetInputValue() : nullptr;
	const FStructProperty* Holder = FindFProperty<FStructProperty>(Column.GetScriptStruct(), TEXT("InputValue"));
	if (!Input || !Holder || Holder->Struct != TBaseStructure<FInstancedStruct>::Get())
	{
		return nullptr;
	}
	const FInstancedStruct* Value = Holder->ContainerPtrToValuePtr<FInstancedStruct>(Column.GetMemory());
	const FStructProperty* Binding = FindFProperty<FStructProperty>(Value->GetScriptStruct(), TEXT("Binding"));
	return Binding && Binding->Struct->IsChildOf(FChooserPropertyBinding::StaticStruct()) ? Binding->ContainerPtrToValuePtr<FChooserPropertyBinding>(Input) : nullptr;
}

FField* FClaireonChooserText::Follow(const UChooserTable* Table, const int32 Context, TArray<FName>& Chain, const UStruct*& OutRoot, FString& OutError)
{
	const TConstArrayView<FInstancedStruct> Contexts = Table->GetContextData();
	const FContextObjectTypeClass* Class = Contexts.IsValidIndex(Context) ? Contexts[Context].GetPtr<FContextObjectTypeClass>() : nullptr;
	const FContextObjectTypeStruct* Struct = Contexts.IsValidIndex(Context) ? Contexts[Context].GetPtr<FContextObjectTypeStruct>() : nullptr;
	OutRoot = Class ? static_cast<const UStruct*>(Class->Class) : Struct ? static_cast<const UStruct*>(Struct->Struct) : nullptr;
	if (!OutRoot)
	{
		OutError = FString::Printf(TEXT("the chooser has no class or struct at ContextData[%d], add a line like 'ContextData[%d] = /Script/Chooser.ContextObjectTypeClass(Class=/Game/ABP_Hero.ABP_Hero_C)'"), Context, Context);
		return nullptr;
	}
	const UStruct* Owner = OutRoot;
	FField* Field = nullptr;
	for (int32 Index = 0; Index < Chain.Num(); ++Index)
	{
		FProperty* Property = Owner ? ClaireonPropertyUtils::FindMember(Owner, Chain[Index].ToString()) : nullptr;
		const UClass* OwnerClass = Cast<UClass>(Owner);
		const UFunction* Function = !Property && OwnerClass ? OwnerClass->FindFunctionByName(Chain[Index]) : nullptr;
		Chain[Index] = Property ? Property->GetFName() : Chain[Index];
		Property = Function ? Function->GetReturnProperty() : Property;
		if (!Property)
		{
			OutError = FString::Printf(TEXT("property '%s' not found on '%s'"), *Chain[Index].ToString(), Owner ? *Owner->GetName() : *Chain[Index - 1].ToString());
			return nullptr;
		}
		const FStructProperty* AsStruct = CastField<FStructProperty>(Property);
		const FObjectProperty* AsObject = CastField<FObjectProperty>(Property);
		Owner = AsStruct ? static_cast<const UStruct*>(AsStruct->Struct) : AsObject ? static_cast<const UStruct*>(AsObject->PropertyClass) : nullptr;
		Field = Property;
	}
	return Field;
}

FString FClaireonChooserText::BindingText(const UChooserTable* Table, const FChooserPropertyBinding& Binding)
{
	TArray<FString> Names;
	const UStruct* Owner = nullptr;
	FString Ignored;
	for (int32 Index = 0; Index < Binding.PropertyBindingChain.Num(); ++Index)
	{
		TArray<FName> Part(Binding.PropertyBindingChain.GetData(), Index + 1);
		const FField* Field = Follow(Table, Binding.ContextIndex, Part, Owner, Ignored);
		const FProperty* Property = CastField<FProperty>(Field);
		// The return value of a function has another name
		Names.Add(Property && Property->GetFName() == Binding.PropertyBindingChain[Index] ? FClaireonPropertyText::MemberName(Property) : Binding.PropertyBindingChain[Index].ToString());
	}
	const FString Path = FString::Join(Names, TEXT("."));
	return Path.IsEmpty() && !Binding.IsBoundToRoot ? FString() : Path.IsEmpty() || Binding.ContextIndex != 0 ? FString::Printf(TEXT("%d:%s"), Binding.ContextIndex, *Path) : Path;
}

TArray<FString> FClaireonChooserText::ColumnNames(const UChooserTable* Table)
{
	TArray<FString> Out;
	for (const FInstancedStruct& Column : Table->ColumnsStructs)
	{
		const FChooserPropertyBinding* Binding = BindingOf(Column);
		FString Name = Binding ? BindingText(Table, *Binding) : FString();
		int32 Last = INDEX_NONE;
		Name = Name.FindLastChar(TEXT('.'), Last) || Name.FindLastChar(TEXT(':'), Last) ? Name.Mid(Last + 1) : Name;
		Name = Name.IsEmpty() ? (Column.IsValid() ? ColumnType(Column.GetScriptStruct()) : TEXT("Empty")) : Name;
		const FString Base = Name;
		for (int32 Number = 2; Out.Contains(Name); ++Number)
		{
			Name = FString::Printf(TEXT("%s_%d"), *Base, Number);
		}
		Out.Add(Name);
	}
	return Out;
}

const UEnum* FClaireonChooserText::EnumOf(const FInstancedStruct& Column)
{
	FChooserParameterBase* Input = Column.IsValid() ? const_cast<FInstancedStruct&>(Column).GetMutable<FChooserColumnBase>().GetInputValue() : nullptr;
	const bool bEnum = Input && const_cast<FInstancedStruct&>(Column).GetMutable<FChooserColumnBase>().GetInputBaseType() == FChooserParameterEnumBase::StaticStruct();
	return bEnum ? static_cast<const FChooserParameterEnumBase*>(Input)->GetEnum() : nullptr;
}

bool FClaireonChooserText::Fits(const FString& Type, const FField* Field)
{
	const FProperty* Property = CastField<FProperty>(Field);
	const FStructProperty* Struct = CastField<FStructProperty>(Field);
	const FByteProperty* Byte = CastField<FByteProperty>(Field);
	if (Type == TEXT("double"))
	{
		return Property->IsA<FFloatProperty>() || Property->IsA<FDoubleProperty>() || Property->IsA<FIntProperty>();
	}
	if (Type == TEXT("bool"))
	{
		return Property->IsA<FBoolProperty>();
	}
	if (Type == TEXT("enum"))
	{
		return Property->IsA<FEnumProperty>() || (Byte && Byte->Enum);
	}
	if (Type == TEXT("object"))
	{
		return Property->IsA<FObjectPropertyBase>();
	}
	return Struct && (Type == TEXT("struct") || Type.IsEmpty() || Struct->Struct->GetStructCPPName() == Type);
}

bool FClaireonChooserText::Bind(UChooserTable* Table, FInstancedStruct& Column, const FString& Path, FString& OutError)
{
	FChooserPropertyBinding* Binding = BindingOf(Column);
	if (!Binding)
	{
		OutError = FString::Printf(TEXT("a %s column takes no binding"), *ColumnType(Column.GetScriptStruct()));
		return false;
	}
	FString Names = Path;
	FString Number;
	int32 Context = 0;
	if (Path.Split(TEXT(":"), &Number, &Names))
	{
		Context = FCString::Atoi(*Number);
	}
	TArray<FString> Parts;
	Names.ParseIntoArray(Parts, TEXT("."));
	TArray<FName> Chain;
	for (const FString& Part : Parts)
	{
		Chain.Add(FName(*Part.TrimStartAndEnd()));
	}
	const UStruct* Root = nullptr;
	FField* Field = Follow(Table, Context, Chain, Root, OutError);
	if (!Root || (!Field && !Chain.IsEmpty()))
	{
		return false;
	}
	const FStructProperty* Holder = FindFProperty<FStructProperty>(Column.GetMutable<FChooserColumnBase>().GetInputType(), TEXT("Binding"));
	const FString Type = Holder->GetMetaData(TEXT("BindingType"));
	if (Field && !Fits(Type, Field))
	{
		OutError = FString::Printf(TEXT("'%s' is a %s, a %s column needs %s"), *Path, *CastField<FProperty>(Field)->GetCPPType(), *ColumnType(Column.GetScriptStruct()), Type == TEXT("double") ? TEXT("a number") : *Type);
		return false;
	}
	Binding->PropertyBindingChain = Chain;
	Binding->ContextIndex = Context;
	Binding->IsBoundToRoot = Chain.IsEmpty();
	Binding->DisplayName = Field ? CastField<FProperty>(Field)->GetDisplayNameText().ToString() : Root->GetDisplayNameText().ToString();
	if (Field)
	{
		Binding->SetPropertyData(Table->GetRootChooser(), Field);
	}
	else if (Holder->Struct->IsChildOf(FChooserStructPropertyBinding::StaticStruct()))
	{
		static_cast<FChooserStructPropertyBinding*>(Binding)->StructType = const_cast<UScriptStruct*>(Cast<UScriptStruct>(Root));
	}
	else if (Holder->Struct->IsChildOf(FChooserObjectPropertyBinding::StaticStruct()))
	{
		static_cast<FChooserObjectPropertyBinding*>(Binding)->AllowedClass = const_cast<UClass*>(Cast<UClass>(Root));
	}
	if (FOutputStructColumn* Output = Column.GetMutablePtr<FOutputStructColumn>())
	{
		Output->StructTypeChanged();
	}
	return true;
}

FString FClaireonChooserText::ResultText(const FInstancedStruct& Result)
{
	if (!Result.IsValid())
	{
		return TEXT("None");
	}
	if (const FAssetChooser* Asset = Result.GetPtr<FAssetChooser>())
	{
		return GetPathNameSafe(Asset->Asset);
	}
	if (const FSoftAssetChooser* Soft = Result.GetPtr<FSoftAssetChooser>())
	{
		return TEXT("soft ") + (Soft->Asset.IsNull() ? TEXT("None") : Soft->Asset.ToString());
	}
	if (const FClassChooser* Class = Result.GetPtr<FClassChooser>())
	{
		return TEXT("class ") + GetPathNameSafe(Class->Class);
	}
	if (const FEvaluateChooser* Other = Result.GetPtr<FEvaluateChooser>())
	{
		return TEXT("evaluate ") + GetPathNameSafe(Other->Chooser);
	}
	if (const FNestedChooser* Inner = Result.GetPtr<FNestedChooser>())
	{
		return TEXT("table ") + GetNameSafe(Inner->Chooser);
	}
	FString Out;
	Result.ExportTextItem(Out, FInstancedStruct(), nullptr, PPF_None, nullptr);
	return Out;
}

UChooserTable* FClaireonChooserText::AddNested(TArray<FTable>& Tables, UChooserTable* Root, const FString& Name)
{
	UChooserTable* Table = NewObject<UChooserTable>(Root, FName(*Name), RF_Transactional | (Root->GetFlags() & RF_Transient));
	Table->RootChooser = Root;
	Root->AddNestedChooser(Table);
	Tables.Add(Open(Table));
	return Table;
}

bool FClaireonChooserText::ParseResult(TArray<FTable>& Tables, UChooserTable* Table, const FString& Text, FInstancedStruct& Out, FString& OutError)
{
	UChooserTable* Root = Table->GetRootChooser();
	if (Text.IsEmpty() || Text == TEXT("None"))
	{
		Out.Reset();
		return true;
	}
	if (Text.StartsWith(TEXT("/Script/")) && Text.EndsWith(TEXT(")")))
	{
		const TCHAR* Buffer = *Text;
		FInstancedStruct Read;
		if (!Read.ImportTextItem(Buffer, PPF_None, Table, GLog) || !Read.IsValid() || !Read.GetScriptStruct()->IsChildOf(FObjectChooserBase::StaticStruct()))
		{
			OutError = FString::Printf(TEXT("value '%s' is no result of a chooser"), *Text);
			return false;
		}
		Out = MoveTemp(Read);
		return true;
	}
	FString Kind;
	FString Path = Text;
	if (!Text.StartsWith(TEXT("/")) && Text.Split(TEXT(" "), &Kind, &Path))
	{
		Path.TrimStartInline();
	}
	if (Kind == TEXT("table"))
	{
		UChooserTable* Inner = FindNested(Root, Path);
		if (!Inner && FindObject<UObject>(Root, *Path))
		{
			OutError = FString::Printf(TEXT("the name '%s' is taken in this asset, use another one for the table"), *Path);
			return false;
		}
		Inner = Inner ? Inner : AddNested(Tables, Root, Path);
		Out.InitializeAs<FNestedChooser>().Chooser = Inner;
		return true;
	}
	UObject* Object = Path == TEXT("None") ? nullptr : LoadObject<UObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Object && Path != TEXT("None"))
	{
		OutError = FString::Printf(TEXT("value '%s': failed to load it. A row is '/Game/Asset', 'soft /Game/Asset', 'class /Game/BP_Hero.BP_Hero_C', 'evaluate /Game/OtherChooser', 'table Name' or None"), *Text);
		return false;
	}
	const UClass* Wanted = Root->OutputObjectType;
	if (Kind == TEXT("evaluate"))
	{
		UChooserTable* Other = Cast<UChooserTable>(Object);
		if (Object && !Other)
		{
			OutError = FString::Printf(TEXT("value '%s' is a %s, not a chooser"), *Path, *Object->GetClass()->GetName());
			return false;
		}
		Out.InitializeAs<FEvaluateChooser>(Other);
		return true;
	}
	if (Kind == TEXT("class"))
	{
		UClass* Class = Cast<UClass>(Object);
		if (Object && (!Class || (Wanted && !Class->IsChildOf(Wanted))))
		{
			OutError = FString::Printf(TEXT("value '%s' is not a class of '%s'"), *Path, *GetNameSafe(Wanted));
			return false;
		}
		Out.InitializeAs<FClassChooser>().Class = Class;
		return true;
	}
	if (!Kind.IsEmpty() && Kind != TEXT("soft"))
	{
		OutError = FString::Printf(TEXT("value '%s': '%s' is not one of soft, class, evaluate, table"), *Text, *Kind);
		return false;
	}
	if (Object && Wanted && Root->ResultType == EObjectChooserResultType::ObjectResult && !Object->IsA(Wanted))
	{
		OutError = FString::Printf(TEXT("value '%s' is a %s, this chooser gives a %s"), *Path, *Object->GetClass()->GetName(), *Wanted->GetName());
		return false;
	}
	if (Kind == TEXT("soft"))
	{
		Out.InitializeAs<FSoftAssetChooser>().Asset = Object;
		return true;
	}
	Out.InitializeAs<FAssetChooser>().Asset = Object;
	return true;
}

const FProperty* FClaireonChooserText::Cell(const FInstancedStruct& Column, const int32 Row, void*& OutValue)
{
	if (!Column.IsValid())
	{
		return nullptr;
	}
	uint8* Memory = const_cast<uint8*>(Column.GetMemory());
	const UScriptStruct* Struct = Column.GetScriptStruct();
	if (Row < 0)
	{
		const FProperty* Property = Struct->FindPropertyByName(Row == ChooserColumn_SpecialIndex_Fallback ? TEXT("FallbackValue") : TEXT("DefaultRowValue"));
		OutValue = Property ? Property->ContainerPtrToValuePtr<void>(Memory) : nullptr;
		return Property;
	}
	const FArrayProperty* Values = FindFProperty<FArrayProperty>(Struct, const_cast<FInstancedStruct&>(Column).GetMutable<FChooserColumnBase>().RowValuesPropertyName());
	if (!Values)
	{
		return nullptr;
	}
	FScriptArrayHelper Array(Values, Values->ContainerPtrToValuePtr<void>(Memory));
	OutValue = Array.IsValidIndex(Row) ? Array.GetRawPtr(Row) : nullptr;
	return OutValue ? Values->Inner : nullptr;
}

FString FClaireonChooserText::EnumText(const UEnum* Enum, const int64 Value)
{
	const int32 Index = Enum ? Enum->GetIndexByValue(Value) : INDEX_NONE;
	return Index == INDEX_NONE ? FString::Printf(TEXT("%lld"), Value) : Enum->GetAuthoredNameStringByIndex(Index);
}

bool FClaireonChooserText::ParseEnum(const UEnum* Enum, const FString& Text, int64& Out, FString& OutError)
{
	TArray<FString> Names;
	for (int32 Index = 0; Enum && Index < Enum->NumEnums() - (Enum->ContainsExistingMax() ? 1 : 0); ++Index)
	{
		Names.Add(Enum->GetAuthoredNameStringByIndex(Index));
		if (Names.Last().Equals(Text, ESearchCase::IgnoreCase) || Enum->GetNameStringByIndex(Index).Equals(Text, ESearchCase::IgnoreCase))
		{
			Out = Enum->GetValueByIndex(Index);
			return true;
		}
	}
	if (Text.IsNumeric())
	{
		Out = FCString::Atoi64(*Text);
		return true;
	}
	OutError = Enum ? FString::Printf(TEXT("value '%s' is not one of %s"), *Text, *FString::Join(Names, TEXT(", "))) : FString::Printf(TEXT("value '%s': the column has no enum yet, bind it first"), *Text);
	return false;
}

FString FClaireonChooserText::CellText(const FInstancedStruct& Column, const FProperty* Property, const void* Value, const UObject* Owner)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	const UScriptStruct* Struct = StructProperty ? StructProperty->Struct.Get() : nullptr;
	const FString Type = Struct ? Struct->GetName() : FString();
	if (Struct == TBaseStructure<FGameplayTagContainer>::Get())
	{
		const FString Tags = static_cast<const FGameplayTagContainer*>(Value)->ToStringSimple();
		return Tags.IsEmpty() ? TEXT("None") : Tags;
	}
	if (Type == TEXT("ChooserFloatRangeRowData"))
	{
		const FChooserFloatRangeRowData* Range = static_cast<const FChooserFloatRangeRowData*>(Value);
		const FString Min = Range->bNoMin ? FString() : FString::SanitizeFloat(Range->Min, 0);
		const FString Max = Range->bNoMax ? FString() : FString::SanitizeFloat(Range->Max, 0);
		return Range->bNoMin && Range->bNoMax ? TEXT("any") : Min + TEXT("..") + Max;
	}
	if (Type == TEXT("ChooserMultiEnumRowData"))
	{
		const uint32 Bits = static_cast<const FChooserMultiEnumRowData*>(Value)->Value;
		TArray<FString> Names;
		for (int32 Bit = 0; Bit < 32; ++Bit)
		{
			if (Bits & (1u << Bit))
			{
				Names.Add(EnumText(EnumOf(Column), Bit));
			}
		}
		return Names.IsEmpty() ? TEXT("any") : FString::Join(Names, TEXT(" | "));
	}
	if (Type == TEXT("ChooserOutputEnumRowData"))
	{
		return EnumText(EnumOf(Column), static_cast<const FChooserOutputEnumRowData*>(Value)->Value);
	}
	if (Type == TEXT("ChooserOutputObjectRowData"))
	{
		return ResultText(static_cast<const FChooserOutputObjectRowData*>(Value)->Value);
	}
	if (Struct == TBaseStructure<FInstancedStruct>::Get())
	{
		const FInstancedStruct* Data = static_cast<const FInstancedStruct*>(Value);
		if (!Data->IsValid())
		{
			return TEXT("()");
		}
		const FStructOnScope Defaults(Data->GetScriptStruct());
		FString Out;
		Data->GetScriptStruct()->ExportText(Out, Data->GetMemory(), Defaults.GetStructMemory(), const_cast<UObject*>(Owner), PPF_None, nullptr);
		return Out;
	}
	if (const FEnumProperty* Bool = CastField<FEnumProperty>(Property))
	{
		// MatchAny, MatchTrue and MatchFalse of a bool column
		return Bool->GetEnum()->GetNameStringByValue(Bool->GetUnderlyingProperty()->GetSignedIntPropertyValue(Value)).Replace(TEXT("Match"), TEXT("")).ToLower();
	}
	const FEnumProperty* Comparison = Struct ? FindFProperty<FEnumProperty>(Struct, TEXT("Comparison")) : nullptr;
	const FProperty* Compared = Comparison ? Struct->FindPropertyByName(TEXT("Value")) : nullptr;
	if (Compared)
	{
		const FString Name = Comparison->GetEnum()->GetNameStringByValue(Comparison->GetUnderlyingProperty()->GetSignedIntPropertyValue(Comparison->ContainerPtrToValuePtr<void>(Value))).Replace(TEXT("Match"), TEXT(""));
		if (Name == TEXT("Any"))
		{
			return TEXT("any");
		}
		FString Text;
		if (const FByteProperty* Byte = CastField<FByteProperty>(Compared))
		{
			Text = EnumText(EnumOf(Column), Byte->GetPropertyValue_InContainer(Value));
		}
		else
		{
			const FObjectPropertyBase* Object = CastField<FObjectPropertyBase>(Compared);
			const FSoftObjectProperty* Soft = CastField<FSoftObjectProperty>(Compared);
			Text = Soft ? Soft->GetPropertyValue_InContainer(Value).ToString() : GetPathNameSafe(Object->GetObjectPropertyValue_InContainer(Value));
			Text = Text.IsEmpty() ? TEXT("None") : Text;
		}
		return Name == TEXT("Equal") ? Text : (Name == TEXT("NotEqual") ? TEXT("not") : *Name) + (TEXT(" ") + Text);
	}
	FString Out;
	Property->ExportTextItem_Direct(Out, Value, nullptr, const_cast<UObject*>(Owner), PPF_None);
	return Out.Contains(TEXT("\"")) || Out.Contains(TEXT("/")) ? Out : FClaireonPropertyText::ShortNumbers(Out);
}

bool FClaireonChooserText::ParseCell(TArray<FTable>& Tables, UChooserTable* Table, const FInstancedStruct& Column, const FProperty* Property, void* Value, const FString& Text, FString& OutError)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	const UScriptStruct* Struct = StructProperty ? StructProperty->Struct.Get() : nullptr;
	const FString Type = Struct ? Struct->GetName() : FString();
	const bool bAny = Text.Equals(TEXT("any"), ESearchCase::IgnoreCase);
	if (Struct == TBaseStructure<FGameplayTagContainer>::Get())
	{
		FGameplayTagContainer Tags;
		TArray<FString> Names;
		(Text == TEXT("None") || bAny ? FString() : Text).ParseIntoArray(Names, TEXT(","));
		for (const FString& Name : Names)
		{
			const FGameplayTag Tag = UGameplayTagsManager::Get().RequestGameplayTag(FName(*Name.TrimStartAndEnd()), false);
			if (!Tag.IsValid())
			{
				OutError = FString::Printf(TEXT("value '%s' is no gameplay tag"), *Name.TrimStartAndEnd());
				return false;
			}
			Tags.AddTag(Tag);
		}
		*static_cast<FGameplayTagContainer*>(Value) = Tags;
		return true;
	}
	if (Type == TEXT("ChooserFloatRangeRowData"))
	{
		FString Min;
		FString Max;
		if (!bAny && !Text.Split(TEXT(".."), &Min, &Max))
		{
			OutError = FString::Printf(TEXT("value '%s' is no range, write '0..100', '..100', '100..' or 'any'"), *Text);
			return false;
		}
		Min.TrimStartAndEndInline();
		Max.TrimStartAndEndInline();
		if ((!Min.IsEmpty() && !Min.IsNumeric()) || (!Max.IsEmpty() && !Max.IsNumeric()))
		{
			OutError = FString::Printf(TEXT("value '%s' is no range of numbers"), *Text);
			return false;
		}
		FChooserFloatRangeRowData* Range = static_cast<FChooserFloatRangeRowData*>(Value);
		Range->bNoMin = Min.IsEmpty();
		Range->bNoMax = Max.IsEmpty();
		Range->Min = Min.IsEmpty() ? Range->Min : FCString::Atof(*Min);
		Range->Max = Max.IsEmpty() ? Range->Max : FCString::Atof(*Max);
		return true;
	}
	if (Type == TEXT("ChooserMultiEnumRowData"))
	{
		uint32 Bits = 0;
		TArray<FString> Names;
		(bAny ? FString() : Text).ParseIntoArray(Names, TEXT("|"));
		for (const FString& Name : Names)
		{
			int64 Bit = 0;
			if (!ParseEnum(EnumOf(Column), Name.TrimStartAndEnd(), Bit, OutError))
			{
				return false;
			}
			if (Bit < 0 || Bit > 31)
			{
				OutError = FString::Printf(TEXT("value '%s' is over 31, a column of many values cannot hold it"), *Name);
				return false;
			}
			Bits |= 1u << Bit;
		}
		static_cast<FChooserMultiEnumRowData*>(Value)->Value = Bits;
		return true;
	}
	if (Type == TEXT("ChooserOutputEnumRowData"))
	{
		int64 Number = 0;
		if (!ParseEnum(EnumOf(Column), Text, Number, OutError))
		{
			return false;
		}
		FChooserOutputEnumRowData* Data = static_cast<FChooserOutputEnumRowData*>(Value);
		Data->Value = static_cast<uint8>(Number);
		Data->ValueName = EnumOf(Column) ? EnumOf(Column)->GetNameByValue(Number) : NAME_None;
		return true;
	}
	if (Type == TEXT("ChooserOutputObjectRowData"))
	{
		// The class of the results says nothing about the objects of an output column
		FInstancedStruct& Data = static_cast<FChooserOutputObjectRowData*>(Value)->Value;
		TGuardValue<TObjectPtr<UClass>> AnyClass(Table->GetRootChooser()->OutputObjectType, nullptr);
		return ParseResult(Tables, Table, Text, Data, OutError);
	}
	if (Struct == TBaseStructure<FInstancedStruct>::Get())
	{
		FInstancedStruct* Data = static_cast<FInstancedStruct*>(Value);
		if (!Data->IsValid())
		{
			OutError = TEXT("the output column has no struct yet, bind it first");
			return false;
		}
		FInstancedStruct Read;
		Read.InitializeAs(Data->GetScriptStruct());
		if (!Data->GetScriptStruct()->ImportText(*Text, Read.GetMutableMemory(), Table, PPF_None, GLog, Data->GetScriptStruct()->GetName()))
		{
			OutError = FString::Printf(TEXT("value '%s' is not '(Member=value,...)' of %s"), *Text, *Data->GetScriptStruct()->GetName());
			return false;
		}
		*Data = MoveTemp(Read);
		return true;
	}
	if (const FEnumProperty* Bool = CastField<FEnumProperty>(Property))
	{
		const int64 Number = Bool->GetEnum()->GetValueByNameString(TEXT("Match") + Text);
		if (Number == INDEX_NONE)
		{
			OutError = FString::Printf(TEXT("value '%s' is not true, false or any"), *Text);
			return false;
		}
		Bool->GetUnderlyingProperty()->SetIntPropertyValue(Value, Number);
		return true;
	}
	const FEnumProperty* Comparison = Struct ? FindFProperty<FEnumProperty>(Struct, TEXT("Comparison")) : nullptr;
	const FProperty* Compared = Comparison ? Struct->FindPropertyByName(TEXT("Value")) : nullptr;
	if (Compared)
	{
		const UEnum* Kinds = Comparison->GetEnum();
		const auto Find = [Kinds](const FString& Name)
		{
			const int64 Plain = Kinds->GetValueByNameString(Name);
			return Plain == INDEX_NONE ? Kinds->GetValueByNameString(TEXT("Match") + Name) : Plain;
		};
		FString Word;
		FString Rest = Text;
		int64 Kind = Find(bAny ? TEXT("Any") : TEXT("Equal"));
		if (!bAny && Text.Split(TEXT(" "), &Word, &Rest))
		{
			const int64 Named = Find(Word == TEXT("not") ? FString(TEXT("NotEqual")) : Word);
			// Names of enum values can have spaces
			Rest = Named == INDEX_NONE ? Text : Rest.TrimStart();
			Kind = Named == INDEX_NONE ? Kind : Named;
		}
		const FByteProperty* Byte = CastField<FByteProperty>(Compared);
		int64 Number = 0;
		if (!bAny && Byte)
		{
			if (!ParseEnum(EnumOf(Column), Rest, Number, OutError))
			{
				return false;
			}
			Byte->SetPropertyValue_InContainer(Value, static_cast<uint8>(Number));
			if (Type == TEXT("ChooserEnumRowData"))
			{
				static_cast<FChooserEnumRowData*>(Value)->ValueName = EnumOf(Column) ? EnumOf(Column)->GetNameByValue(Number) : NAME_None;
			}
		}
		else if (!bAny)
		{
			UObject* Object = Rest == TEXT("None") ? nullptr : LoadObject<UObject>(nullptr, *Rest, nullptr, LOAD_NoWarn | LOAD_Quiet);
			const FObjectPropertyBase* ObjectProperty = CastField<FObjectPropertyBase>(Compared);
			if (Rest != TEXT("None") && (!Object || !Object->IsA(ObjectProperty->PropertyClass)))
			{
				OutError = FString::Printf(TEXT("value '%s' is no %s"), *Rest, *ObjectProperty->PropertyClass->GetName());
				return false;
			}
			ObjectProperty->SetObjectPropertyValue_InContainer(Value, Object);
		}
		Comparison->GetUnderlyingProperty()->SetIntPropertyValue(Comparison->ContainerPtrToValuePtr<void>(Value), Kind);
		return true;
	}
	if (!Property->ImportText_Direct(*Text, Value, Table, PPF_None))
	{
		OutError = FString::Printf(TEXT("value '%s' is no %s"), *Text, *Property->GetCPPType());
		return false;
	}
	return true;
}

FInstancedStruct FClaireonChooserText::NewColumn(const FInstancedStruct& Column)
{
	FInstancedStruct Out;
	Out.InitializeAs(Column.GetScriptStruct());
	if (FOutputStructColumn* Output = Out.GetMutablePtr<FOutputStructColumn>())
	{
		// The binding gives the type of the values
		Output->InputValue = Column.Get<FOutputStructColumn>().InputValue;
		Output->StructTypeChanged();
	}
	return Out;
}

FString FClaireonChooserText::WriteCells(const UChooserTable* Table, const TArray<FString>& Names, const int32 Row)
{
	FString Out;
	for (int32 Index = 0; Index < Table->ColumnsStructs.Num(); ++Index)
	{
		const FInstancedStruct& Column = Table->ColumnsStructs[Index];
		void* Value = nullptr;
		const FProperty* Property = Cell(Column, Row, Value);
		if (!Property)
		{
			continue;
		}
		// Rows are compared with what a new row gets, the default and the fallback with those of a new column
		const FInstancedStruct Fresh = NewColumn(Column);
		void* Default = nullptr;
		const FProperty* DefaultProperty = Cell(Row >= 0 ? Column : Fresh, Row >= 0 ? INDEX_NONE : Row, Default);
		const FString Text = CellText(Column, Property, Value, Table);
		if (!DefaultProperty || Text != CellText(Column, DefaultProperty, Default, Table))
		{
			Out += FString::Printf(TEXT("  %s = %s\n"), *Names[Index], *Text);
		}
	}
	return Out;
}

FString FClaireonChooserText::WriteTable(const UChooserTable* Table, const FString& Filter)
{
	FString Out = FClaireonPropertyText::Write(Table, FString(), { TEXT("ColumnsStructs") });
	const TArray<FString> Names = ColumnNames(Table);
	for (int32 Index = 0; Index < Names.Num(); ++Index)
	{
		const FInstancedStruct& Column = Table->ColumnsStructs[Index];
		if (!Column.IsValid())
		{
			continue;
		}
		const FChooserPropertyBinding* Binding = BindingOf(Column);
		const FString Bound = Binding ? BindingText(Table, *Binding) : FString();
		Out += FString::Printf(TEXT("column %s = %s%s\n"), *Names[Index], *ColumnType(Column.GetScriptStruct()), Bound.IsEmpty() ? TEXT("") : *(TEXT(" <- ") + Bound));

		const FInstancedStruct Fresh = NewColumn(Column);
		const FName Rows = const_cast<FInstancedStruct&>(Column).GetMutable<FChooserColumnBase>().RowValuesPropertyName();
		TSet<FName> Skip = { TEXT("DefaultRowValue"), Rows };
		if (Binding || !const_cast<FInstancedStruct&>(Column).GetMutable<FChooserColumnBase>().GetInputValue())
		{
			Skip.Add(TEXT("InputValue"));
		}
		Out += FClaireonPropertyText::WriteStruct(Column.GetScriptStruct(), Column.GetMemory(), Table, TEXT("  "), Skip);
		void* Value = nullptr;
		void* Default = nullptr;
		const FProperty* Property = Cell(Column, INDEX_NONE, Value);
		const FProperty* DefaultProperty = Cell(Fresh, INDEX_NONE, Default);
		const FString Text = Property ? CellText(Column, Property, Value, Table) : FString();
		if (Property && Text != CellText(Column, DefaultProperty, Default, Table))
		{
			Out += FString::Printf(TEXT("  Default = %s\n"), *Text);
		}
	}
	for (int32 Row = 0; Row < Table->ResultsStructs.Num(); ++Row)
	{
		const bool bDisabled = Table->DisabledRows.IsValidIndex(Row) && Table->DisabledRows[Row];
		const FString Text = FString::Printf(TEXT("row %d = %s%s\n"), Row, *ResultText(Table->ResultsStructs[Row]), bDisabled ? TEXT(", disabled") : TEXT("")) + WriteCells(Table, Names, Row);
		if (Filter.IsEmpty() || Text.Contains(Filter))
		{
			Out += Text;
		}
	}
	const FString Cells = WriteCells(Table, Names, ChooserColumn_SpecialIndex_Fallback);
	if (Table->FallbackResult.IsValid() || !Cells.IsEmpty())
	{
		Out += FString::Printf(TEXT("fallback = %s\n"), *ResultText(Table->FallbackResult)) + Cells;
	}
	return Out;
}

FString FClaireonChooserText::Write(const UChooserTable* Chooser, const FString& Filter)
{
	FString Out = WriteTable(Chooser, Filter);
	for (const UChooserTable* Table : Nested(Chooser))
	{
		const FString Text = WriteTable(Table, Filter);
		if (Filter.IsEmpty() || Text.Contains(TEXT("\nrow ")))
		{
			Out += FString::Printf(TEXT("table %s\n"), *Table->GetName()) + Text;
		}
	}
	return Out;
}

FClaireonChooserText::FTable FClaireonChooserText::Open(UChooserTable* Table)
{
	FTable Out;
	Out.Table = Table;
	Out.Columns = ColumnNames(Table);
	Table->DisabledRows.SetNumZeroed(Table->ResultsStructs.Num());
	for (FInstancedStruct& Column : Table->ColumnsStructs)
	{
		if (Column.IsValid())
		{
			Column.GetMutable<FChooserColumnBase>().SetNumRows(Table->ResultsStructs.Num());
		}
	}
	for (int32 Row = 0; Row < Table->ResultsStructs.Num(); ++Row)
	{
		Out.Order.Add(Row);
	}
	return Out;
}

bool FClaireonChooserText::RunTable(UChooserTable* Root, TArray<FTable>& Tables, int32& Current, const FString& Name, const bool bDelete, FString& OutError)
{
	if (Name.IsEmpty() && !bDelete)
	{
		Current = 0;
		return true;
	}
	UChooserTable* Table = FindNested(Root, Name);
	if (bDelete)
	{
		if (!Table)
		{
			OutError = FString::Printf(TEXT("no table '%s' to delete"), *Name);
			return false;
		}
		for (const FTable& Other : Tables)
		{
			for (const int32 Row : Other.Order)
			{
				const FNestedChooser* Result = Other.Table->ResultsStructs[Row].GetPtr<FNestedChooser>();
				if (Result && Result->Chooser == Table && Other.Table != Table)
				{
					OutError = FString::Printf(TEXT("table '%s' is the result of row %d of %s, delete or change that row first"), *Name, Row, *Other.Table->GetName());
					return false;
				}
			}
		}
		Root->RemoveNestedChooser(Table);
		Tables.RemoveAll([Table](const FTable& Other) { return Other.Table == Table; });
		Current = 0;
		return true;
	}
	if (!Table && FindObject<UObject>(Root, *Name))
	{
		OutError = FString::Printf(TEXT("the name '%s' is taken in this asset, use another one for the table"), *Name);
		return false;
	}
	Table = Table ? Table : AddNested(Tables, Root, Name);
	Current = Tables.IndexOfByPredicate([Table](const FTable& Other) { return Other.Table == Table; });
	// An output cell made it
	Current = Current == INDEX_NONE ? Tables.Add(Open(Table)) : Current;
	return true;
}

bool FClaireonChooserText::RunColumn(FTable& Table, const FString& Text, int32& OutColumn, FString& OutError)
{
	FString Head = Text;
	FString Path;
	const bool bBind = Text.Split(TEXT("<-"), &Head, &Path);
	Path.TrimStartAndEndInline();
	FString Name = Head;
	FString Type;
	Head.Split(TEXT("="), &Name, &Type);
	Name.TrimStartAndEndInline();
	Type.TrimStartAndEndInline();
	OutColumn = Table.Columns.IndexOfByPredicate([&Name](const FString& Other) { return Other.Equals(Name, ESearchCase::IgnoreCase); });
	if (OutColumn == INDEX_NONE)
	{
		if (Name.IsEmpty() || Type.IsEmpty())
		{
			OutError = FString::Printf(TEXT("no column '%s', a new one is 'column Name = Type <- Path'. Columns: %s"), *Name, *FString::Join(Table.Columns, TEXT(", ")));
			return false;
		}
		const UScriptStruct* Struct = FindFirstObject<UScriptStruct>(*(Type + TEXT("Column")), EFindFirstObjectOptions::NativeFirst);
		if (!Struct || !Struct->IsChildOf(FChooserColumnBase::StaticStruct()) || Struct == FChooserColumnBase::StaticStruct() || Struct->HasMetaData(TEXT("Hidden")))
		{
			TArray<FString> Types;
			for (TObjectIterator<UScriptStruct> It; It; ++It)
			{
				if (It->IsChildOf(FChooserColumnBase::StaticStruct()) && *It != FChooserColumnBase::StaticStruct() && !It->HasMetaData(TEXT("Hidden")))
				{
					Types.Add(ColumnType(*It));
				}
			}
			Types.Sort();
			OutError = FString::Printf(TEXT("type '%s' of the column is not one of %s"), *Type, *FString::Join(Types, TEXT(", ")));
			return false;
		}
		FInstancedStruct New;
		New.InitializeAs(Struct);
		FChooserColumnBase& Column = New.GetMutable<FChooserColumnBase>();
		Column.Initialize(Table.Table);
		// Random columns stay at the end
		OutColumn = Table.Columns.Num();
		while (OutColumn > 0 && !Column.IsRandomizeColumn() && Table.Table->ColumnsStructs[OutColumn - 1].IsValid() && Table.Table->ColumnsStructs[OutColumn - 1].Get<FChooserColumnBase>().IsRandomizeColumn())
		{
			--OutColumn;
		}
		Column.SetNumRows(Table.Table->ResultsStructs.Num());
		Table.Table->ColumnsStructs.Insert(MoveTemp(New), OutColumn);
		Table.Columns.Insert(Name, OutColumn);
	}
	FInstancedStruct& Column = Table.Table->ColumnsStructs[OutColumn];
	if (!Type.IsEmpty() && !ColumnType(Column.GetScriptStruct()).Equals(Type, ESearchCase::IgnoreCase))
	{
		OutError = FString::Printf(TEXT("column '%s' is a %s, delete it to make a %s"), *Name, *ColumnType(Column.GetScriptStruct()), *Type);
		return false;
	}
	const FChooserPropertyBinding* Binding = BindingOf(Column);
	return !bBind || (Binding && BindingText(Table.Table, *Binding) == Path) || Bind(Table.Table, Column, Path, OutError);
}

bool FClaireonChooserText::RunRow(TArray<FTable>& Tables, FTable& Table, const FString& Text, int32& OutRow, FString& OutError)
{
	FString Head = Text;
	FString Result;
	const bool bResult = Text.Split(TEXT("="), &Head, &Result);
	FString Place;
	const bool bPlace = Head.Split(TEXT("at "), &Head, &Place);
	Head.TrimStartAndEndInline();
	Place.TrimStartAndEndInline();
	Result.TrimStartAndEndInline();
	UChooserTable* Chooser = Table.Table;
	const int32 Count = Chooser->ResultsStructs.Num();
	OutRow = Head.IsEmpty() ? Count : FCString::Atoi(*Head);
	if ((!Head.IsEmpty() && !Head.IsNumeric()) || (bPlace && !Place.IsNumeric()) || OutRow < 0 || OutRow > Count || (OutRow < Count && !Table.Order.Contains(OutRow)))
	{
		OutError = FString::Printf(TEXT("no row '%s', the rows are 0 to %d, 'row = Result' adds one, 'row at 0 = Result' puts it before row 0"), *Text, Count - 1);
		return false;
	}
	if (OutRow == Count)
	{
		if (!bResult)
		{
			OutError = TEXT("a new row needs a result, like 'row = /Game/Asset' or 'row = None'");
			return false;
		}
		Chooser->ResultsStructs.AddDefaulted();
		Chooser->DisabledRows.Add(false);
		for (FInstancedStruct& Column : Chooser->ColumnsStructs)
		{
			if (Column.IsValid())
			{
				Column.GetMutable<FChooserColumnBase>().InsertRows(Count, 1);
			}
		}
		Table.Order.Add(OutRow);
	}
	if (bPlace)
	{
		const int32 Before = FCString::Atoi(*Place);
		Table.Order.Remove(OutRow);
		const int32 Index = Table.Order.Find(Before);
		Table.Order.Insert(OutRow, Index == INDEX_NONE ? Table.Order.Num() : Index);
	}
	if (!bResult)
	{
		return true;
	}
	Chooser->DisabledRows[OutRow] = Result.RemoveFromEnd(TEXT("disabled")) && Result.TrimEnd().EndsWith(TEXT(","));
	if (Chooser->DisabledRows[OutRow])
	{
		Result = Result.TrimEnd().LeftChop(1).TrimEnd();
	}
	if (Result == ResultText(Chooser->ResultsStructs[OutRow]))
	{
		return true;
	}
	FInstancedStruct New;
	if (!ParseResult(Tables, Chooser, Result, New, OutError))
	{
		return false;
	}
	Chooser->ResultsStructs[OutRow] = MoveTemp(New);
	UObject* Object = Chooser->ResultsStructs[OutRow].IsValid() ? Chooser->ResultsStructs[OutRow].Get<FObjectChooserBase>().GetReferencedObject() : nullptr;
	for (FInstancedStruct& Column : Chooser->ColumnsStructs)
	{
		if (Object && Column.IsValid() && Column.Get<FChooserColumnBase>().AutoPopulates())
		{
			Column.GetMutable<FChooserColumnBase>().AutoPopulate(OutRow, Object);
		}
	}
	return true;
}

bool FClaireonChooserText::RunCell(FTable& Table, const int32 Row, const FString& Line, FString& OutError)
{
	FString Name;
	FString Text;
	Line.Split(TEXT("="), &Name, &Text);
	Name.TrimStartAndEndInline();
	const int32 Index = Table.Columns.IndexOfByPredicate([&Name](const FString& Other) { return Other.Equals(Name, ESearchCase::IgnoreCase); });
	if (Name.IsEmpty() || Index == INDEX_NONE)
	{
		OutError = FString::Printf(TEXT("no column '%s'. Columns: %s"), *Name, *FString::Join(Table.Columns, TEXT(", ")));
		return false;
	}
	void* Value = nullptr;
	const FInstancedStruct& Column = Table.Table->ColumnsStructs[Index];
	const FProperty* Property = Cell(Column, Row, Value);
	if (!Property)
	{
		OutError = FString::Printf(TEXT("column '%s' has no value for %s"), *Name, Row == ChooserColumn_SpecialIndex_Fallback ? TEXT("the fallback, only output columns have one") : TEXT("a row"));
		return false;
	}
	TArray<FTable> None;
	if (!ParseCell(None, Table.Table, Column, Property, Value, Text.TrimStartAndEnd(), OutError))
	{
		OutError = FString::Printf(TEXT("column '%s': %s"), *Name, *OutError);
		return false;
	}
	return true;
}

bool FClaireonChooserText::Delete(UChooserTable* Root, TArray<FTable>& Tables, FTable& Table, const FString& Text, FString& OutError)
{
	FString Kind = Text;
	FString Name;
	Text.Split(TEXT(" "), &Kind, &Name);
	Name.TrimStartAndEndInline();
	if (Kind == TEXT("row"))
	{
		if (!Name.IsNumeric() || Table.Order.Remove(FCString::Atoi(*Name)) == 0)
		{
			OutError = FString::Printf(TEXT("no row '%s' to delete"), *Name);
			return false;
		}
		return true;
	}
	const int32 Index = Table.Columns.IndexOfByPredicate([&Name](const FString& Other) { return Other.Equals(Name, ESearchCase::IgnoreCase); });
	if (Index == INDEX_NONE)
	{
		OutError = FString::Printf(TEXT("no column '%s' to delete. Columns: %s"), *Name, *FString::Join(Table.Columns, TEXT(", ")));
		return false;
	}
	Table.Table->ColumnsStructs.RemoveAt(Index);
	Table.Columns.RemoveAt(Index);
	return true;
}

void FClaireonChooserText::Arrange(FTable& Table)
{
	UChooserTable* Chooser = Table.Table;
	TArray<int32> Now;
	for (int32 Row = 0; Row < Chooser->ResultsStructs.Num(); ++Row)
	{
		Now.Add(Row);
	}
	for (int32 To = 0; To < Table.Order.Num(); ++To)
	{
		const int32 From = Now.Find(Table.Order[To]);
		if (From == To)
		{
			continue;
		}
		const FInstancedStruct Result = Chooser->ResultsStructs[From];
		const bool bDisabled = Chooser->DisabledRows[From];
		Now.RemoveAt(From);
		Now.Insert(Table.Order[To], To);
		Chooser->ResultsStructs.RemoveAt(From);
		Chooser->ResultsStructs.Insert(Result, To);
		Chooser->DisabledRows.RemoveAt(From);
		Chooser->DisabledRows.Insert(bDisabled, To);
		for (FInstancedStruct& Column : Chooser->ColumnsStructs)
		{
			if (Column.IsValid())
			{
				Column.GetMutable<FChooserColumnBase>().MoveRow(From, To);
			}
		}
	}
	// What was deleted is at the end now
	Chooser->ResultsStructs.SetNum(Table.Order.Num());
	Chooser->DisabledRows.SetNum(Table.Order.Num());
	for (FInstancedStruct& Column : Chooser->ColumnsStructs)
	{
		if (Column.IsValid())
		{
			Column.GetMutable<FChooserColumnBase>().SetNumRows(Table.Order.Num());
		}
	}
}

bool FClaireonChooserText::RunLine(UChooserTable* Root, TArray<FTable>& Tables, int32& Current, int32& Row, int32& Column, const FString& Line, FString& OutError)
{
	const auto Starts = [&Line](const TCHAR* Word) { return Line == Word || Line.StartsWith(FString(Word) + TEXT(" ")); };
	if (Starts(TEXT("table")) || Starts(TEXT("del table")))
	{
		const bool bDelete = Starts(TEXT("del table"));
		Row = Column = INDEX_NONE;
		return RunTable(Root, Tables, Current, Line.Mid(bDelete ? 9 : 5).TrimStartAndEnd(), bDelete, OutError);
	}
	if (Starts(TEXT("del row")) || Starts(TEXT("del column")))
	{
		Row = Column = INDEX_NONE;
		return Delete(Root, Tables, Tables[Current], Line.Mid(4).TrimStart(), OutError);
	}
	if (Starts(TEXT("column")))
	{
		Row = INDEX_NONE;
		return RunColumn(Tables[Current], Line.Mid(6), Column, OutError);
	}
	if (Starts(TEXT("row")))
	{
		Column = INDEX_NONE;
		// Results can add tables to the list
		FTable Table = Tables[Current];
		const bool bOk = RunRow(Tables, Table, Line.Mid(3).TrimStart(), Row, OutError);
		Tables[Current] = Table;
		return bOk;
	}
	UChooserTable* Table = Tables[Current].Table;
	if (Starts(TEXT("fallback")))
	{
		FString Result;
		Column = INDEX_NONE;
		Row = ChooserColumn_SpecialIndex_Fallback;
		if (!Line.Split(TEXT("="), nullptr, &Result))
		{
			return true;
		}
		Result.TrimStartAndEndInline();
		return Result == ResultText(Table->FallbackResult) || ParseResult(Tables, Table, Result, Table->FallbackResult, OutError);
	}
	if (Row != INDEX_NONE)
	{
		return RunCell(Tables[Current], Row, Line, OutError);
	}
	if (Column != INDEX_NONE)
	{
		FString Name;
		FString Text;
		if (Line.Split(TEXT("="), &Name, &Text) && Name.TrimStartAndEnd() == TEXT("Default"))
		{
			void* Value = nullptr;
			const FProperty* Property = Cell(Table->ColumnsStructs[Column], INDEX_NONE, Value);
			return Property && ParseCell(Tables, Table, Table->ColumnsStructs[Column], Property, Value, Text.TrimStartAndEnd(), OutError);
		}
		const bool bElement = Line.StartsWith(TEXT("del "));
		const FString Path = FString::Printf(TEXT("ColumnsStructs[%d]."), Column);
		return FClaireonPropertyText::Apply(Table, bElement ? TEXT("del ") + Path + Line.Mid(4).TrimStart() : Path + Line, OutError, false);
	}
	return FClaireonPropertyText::Apply(Table, Line, OutError);
}

bool FClaireonChooserText::Run(UChooserTable* Chooser, const FLines& Lines, FString& OutError)
{
	TArray<FTable> Tables;
	for (UChooserTable* Table : Nested(Chooser))
	{
		Table->Modify();
		Tables.Add(Open(Table));
	}
	Tables.Insert(Open(Chooser), 0);
	int32 Current = 0;
	int32 Row = INDEX_NONE;
	int32 Column = INDEX_NONE;
	for (const TPair<int32, FString>& Line : Lines)
	{
		if (!RunLine(Chooser, Tables, Current, Row, Column, Line.Value, OutError))
		{
			OutError = FString::Printf(TEXT("script line %d: %s: %s"), Line.Key, *Tables[Current].Table->GetName(), *OutError);
			return false;
		}
	}
	for (FTable& Table : Tables)
	{
		Arrange(Table);
	}
	for (const FTable& Table : Tables)
	{
		Table.Table->Compile(true);
		Table.Table->PostEditChange();
	}
	return true;
}
