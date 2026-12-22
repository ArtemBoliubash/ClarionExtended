// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonTableText.h"
#include "Tools/ClaireonPropertyText.h"
#include "DataTableEditorUtils.h"
#include "Engine/CompositeDataTable.h"
#include "Engine/DataTable.h"
#include "Internationalization/StringTable.h"
#include "Internationalization/StringTableCore.h"
#include "UObject/UObjectHash.h"
#include "UObject/UnrealType.h"

bool FClaireonTableText::IsTable(const UObject* Asset)
{
	return Asset && (Asset->IsA<UDataTable>() || Asset->IsA<UStringTable>());
}

FString FClaireonTableText::Write(const UObject* Asset, const FString& Filter)
{
	const UDataTable* Table = Cast<UDataTable>(Asset);
	return Table ? WriteRows(Table, Filter) : WriteStrings(CastChecked<UStringTable>(Asset), Filter);
}

bool FClaireonTableText::Run(UObject* Asset, const FLines& Lines, const bool bCheckOnly, FString& OutError)
{
	UDataTable* Table = Cast<UDataTable>(Asset);
	return Table ? RunRows(Table, Lines, OutError) : RunStrings(CastChecked<UStringTable>(Asset), Lines, bCheckOnly, OutError);
}

FString FClaireonTableText::Columns(const UScriptStruct* Struct)
{
	TArray<FString> Names;
	for (TFieldIterator<FProperty> It(Struct); It; ++It)
	{
		FString Extended;
		const FString Type = It->GetCPPType(&Extended);
		Names.Add(FClaireonPropertyText::MemberName(*It) + TEXT(": ") + Type + Extended);
	}
	return FString::Join(Names, TEXT(", "));
}

FString FClaireonTableText::WriteRows(const UDataTable* Table, const FString& Filter)
{
	const UScriptStruct* Struct = Table->GetRowStruct();
	if (!Struct)
	{
		return TEXT("# the table has no row struct\n");
	}
	FString Rows;
	int32 Shown = 0;
	for (const TPair<FName, uint8*>& Row : Table->GetRowMap())
	{
		const FString Text = FString::Printf(TEXT("row %s\n"), *Row.Key.ToString()) + FClaireonPropertyText::WriteStruct(Struct, Row.Value, Table, TEXT("  "));
		if (Filter.IsEmpty() || Text.Contains(Filter))
		{
			Rows += Text;
			++Shown;
		}
	}
	FString Out = FString::Printf(TEXT("# %d of %d row(s) of %s, values equal to the defaults are left out\n# columns %s\n"), Shown, Table->GetRowMap().Num(), *Struct->GetPathName(), *Columns(Struct));
	if (Table->IsA<UCompositeDataTable>())
	{
		Out += TEXT("# composite table, change the rows in its ParentTables\n");
	}
	return Out + FClaireonPropertyText::Write(Table, FString(), {TEXT("RowStruct")}) + Rows;
}

void FClaireonTableText::StoreRow(UDataTable* Table, const FName Name, UClaireonTableRow* Holder)
{
	if (!Holder)
	{
		return;
	}
	// Objects made for the row have to live in the table
	TArray<UObject*> Objects;
	GetObjectsWithOuter(Holder, Objects, false);
	for (UObject* Object : Objects)
	{
		Object->Rename(nullptr, Table, REN_DontCreateRedirectors);
	}
	if (uint8* Current = Table->FindRowUnchecked(Name))
	{
		Table->GetRowStruct()->CopyScriptStruct(Current, Holder->Row.GetMemory());
		return;
	}
	Table->AddRow(Name, Holder->Row.GetMemory(), Table->GetRowStruct());
}

bool FClaireonTableText::RunRows(UDataTable* Table, const FLines& Lines, FString& OutError)
{
	const UScriptStruct* Struct = Table->GetRowStruct();
	UClaireonTableRow* Holder = nullptr;
	FName Name;
	bool bRows = false;
	bool bOk = true;
	FDataTableEditorUtils::BroadcastPreChange(Table, FDataTableEditorUtils::EDataTableChangeInfo::RowList);
	for (const TPair<int32, FString>& Line : Lines)
	{
		const bool bDelete = Line.Value.StartsWith(TEXT("del row "));
		if (bDelete || Line.Value.StartsWith(TEXT("row ")))
		{
			StoreRow(Table, Name, Holder);
			Holder = nullptr;
			bRows = true;
			Name = FName(*Line.Value.Mid(bDelete ? 8 : 4).TrimStartAndEnd());
			const uint8* Current = Struct && !Name.IsNone() ? Table->FindRowUnchecked(Name) : nullptr;
			if (Table->IsA<UCompositeDataTable>())
			{
				OutError = TEXT("the rows of a composite table come from its ParentTables, change them there");
			}
			else if (!Struct)
			{
				OutError = TEXT("the table has no row struct");
			}
			else if (Name.IsNone())
			{
				OutError = TEXT("a row needs a name, like 'row Name'");
			}
			else if (bDelete && !Current)
			{
				OutError = FString::Printf(TEXT("no row '%s' to delete"), *Name.ToString());
			}
			else if (bDelete)
			{
				// Keeps the order of the other rows
				FDataTableEditorUtils::RemoveRow(Table, Name);
				continue;
			}
			else
			{
				Holder = NewObject<UClaireonTableRow>(Table, NAME_None, RF_Transient);
				Holder->Row.InitializeAs(Struct, Current);
				continue;
			}
			bOk = false;
		}
		else if (Holder)
		{
			const bool bElement = Line.Value.StartsWith(TEXT("del "));
			bOk = FClaireonPropertyText::Apply(Holder, bElement ? TEXT("del Row.") + Line.Value.Mid(4).TrimStart() : TEXT("Row.") + Line.Value, OutError);
			if (!bOk)
			{
				OutError = FString::Printf(TEXT("row '%s': %s. Columns: %s"), *Name.ToString(), *OutError, *Columns(Struct));
			}
		}
		else if (bRows)
		{
			OutError = FString::Printf(TEXT("'%s' belongs to no row, start with a 'row Name' line"), *Line.Value);
			bOk = false;
		}
		else if (Line.Value.StartsWith(TEXT("RowStruct")))
		{
			OutError = TEXT("the row struct of a table cannot be changed");
			bOk = false;
		}
		else
		{
			bOk = FClaireonPropertyText::Apply(Table, Line.Value, OutError);
		}
		if (!bOk)
		{
			OutError = FString::Printf(TEXT("script line %d: %s: %s"), Line.Key, *Table->GetName(), *OutError);
			Holder = nullptr;
			break;
		}
	}
	StoreRow(Table, Name, Holder);
	Table->HandleDataTableChanged();
	FDataTableEditorUtils::BroadcastPostChange(Table, FDataTableEditorUtils::EDataTableChangeInfo::RowList);
	return bOk;
}

FString FClaireonTableText::WriteStrings(const UStringTable* Table, const FString& Filter)
{
	FString Strings;
	int32 Shown = 0;
	int32 Count = 0;
	Table->GetStringTable()->EnumerateSourceStrings([&Strings, &Shown, &Count, &Filter](const FString& Key, const FString& Text)
	{
		++Count;
		if (Filter.IsEmpty() || Key.Contains(Filter) || Text.Contains(Filter))
		{
			++Shown;
			// A key that a line could not be split at needs quotes
			int32 Index = INDEX_NONE;
			const bool bQuotes = Key.FindChar(TEXT('='), Index) || Key.FindChar(TEXT('#'), Index) || Key.StartsWith(TEXT("del ")) || Key.StartsWith(TEXT("asset /")) || Key.TrimStartAndEnd() != Key;
			Strings += FString::Printf(TEXT("%s = \"%s\"\n"), bQuotes ? *(TEXT("\"") + Key + TEXT("\"")) : *Key, *Text.Replace(TEXT("\r"), TEXT("")).Replace(TEXT("\n"), TEXT("\\n")));
		}
		return true;
	});
	return FString::Printf(TEXT("# %d of %d string(s), namespace %s\n"), Shown, Count, *Table->GetStringTable()->GetNamespace()) + Strings;
}

bool FClaireonTableText::SplitString(const FString& Line, FString& OutKey, FString& OutText)
{
	int32 Equals = INDEX_NONE;
	if (Line.StartsWith(TEXT("\"")))
	{
		const int32 Quote = Line.Find(TEXT("\""), ESearchCase::CaseSensitive, ESearchDir::FromStart, 1);
		OutKey = Line.Mid(1, Quote - 1);
		Equals = Quote == INDEX_NONE ? INDEX_NONE : Line.Find(TEXT("="), ESearchCase::CaseSensitive, ESearchDir::FromStart, Quote);
	}
	else if (Line.FindChar(TEXT('='), Equals))
	{
		OutKey = Line.Left(Equals).TrimEnd();
	}
	if (Equals == INDEX_NONE || OutKey.IsEmpty())
	{
		return false;
	}
	OutText = Line.Mid(Equals + 1).TrimStartAndEnd();
	if (OutText.Len() < 2 || !OutText.StartsWith(TEXT("\"")) || !OutText.EndsWith(TEXT("\"")))
	{
		return false;
	}
	OutText = OutText.Mid(1, OutText.Len() - 2).Replace(TEXT("\\n"), TEXT("\n"));
	return true;
}

bool FClaireonTableText::RunStrings(UStringTable* Table, const FLines& Lines, const bool bCheckOnly, FString& OutError)
{
	const FStringTableRef Strings = Table->GetMutableStringTable();
	// Keys that earlier lines of the script made or deleted
	TMap<FString, bool> Changed;
	for (const TPair<int32, FString>& Line : Lines)
	{
		FString Key;
		FString Text;
		if (Line.Value.StartsWith(TEXT("del ")))
		{
			Key = Line.Value.Mid(4).TrimStartAndEnd().TrimQuotes();
			const bool* bExists = Changed.Find(Key);
			if (Key.IsEmpty() || !(bExists ? *bExists : Strings->FindEntry(Key).IsValid()))
			{
				OutError = FString::Printf(TEXT("script line %d: %s: no key '%s' to delete"), Line.Key, *Table->GetName(), *Key);
				return false;
			}
			Changed.Add(Key, false);
			if (!bCheckOnly)
			{
				Strings->RemoveSourceString(Key);
			}
			continue;
		}
		if (!SplitString(Line.Value, Key, Text))
		{
			OutError = FString::Printf(TEXT("script line %d: %s: '%s' is not 'Key = \"text\"' or 'del Key'"), Line.Key, *Table->GetName(), *Line.Value);
			return false;
		}
		Changed.Add(Key, true);
		if (!bCheckOnly)
		{
			Strings->SetSourceString(Key, Text);
		}
	}
	return true;
}
