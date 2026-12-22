// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"

class UChooserTable;
class UEnum;
struct FChooserColumnBase;
struct FChooserPropertyBinding;

/** Chooser Tables as 'column', 'row', 'fallback' and 'table' blocks */
class FClaireonChooserText
{
public:
	using FLines = TArray<TPair<int32, FString>>;

	/** Filter keeps only the rows that have this text */
	static FString Write(const UChooserTable* Chooser, const FString& Filter);
	static bool Run(UChooserTable* Chooser, const FLines& Lines, FString& OutError);

private:
	/** One table of the asset while its lines run */
	struct FTable
	{
		UChooserTable* Table = nullptr;
		/** Names of the columns in their order */
		TArray<FString> Columns;
		/** Rows by the numbers they had before the script, in their new order */
		TArray<int32> Order;
	};

	static FString WriteTable(const UChooserTable* Table, const FString& Filter);
	/** A column of the same type and binding as the editor makes it */
	static FInstancedStruct NewColumn(const FInstancedStruct& Column);
	static FString WriteCells(const UChooserTable* Table, const TArray<FString>& Names, int32 Row);

	static bool RunLine(UChooserTable* Root, TArray<FTable>& Tables, int32& Current, int32& Row, int32& Column, const FString& Line, FString& OutError);
	static bool RunTable(UChooserTable* Root, TArray<FTable>& Tables, int32& Current, const FString& Name, bool bDelete, FString& OutError);
	static bool RunColumn(FTable& Table, const FString& Text, int32& OutColumn, FString& OutError);
	static bool RunRow(TArray<FTable>& Tables, FTable& Table, const FString& Text, int32& OutRow, FString& OutError);
	static bool RunCell(FTable& Table, int32 Row, const FString& Line, FString& OutError);
	static bool Delete(UChooserTable* Root, TArray<FTable>& Tables, FTable& Table, const FString& Text, FString& OutError);
	/** Moves and removes the rows at the end, so numbers in a script are those that were read */
	static void Arrange(FTable& Table);

	static FTable Open(UChooserTable* Table);
	static TArray<UChooserTable*> Nested(const UChooserTable* Root);
	static UChooserTable* FindNested(const UChooserTable* Root, const FString& Name);
	static UChooserTable* AddNested(TArray<FTable>& Tables, UChooserTable* Root, const FString& Name);

	static TArray<FString> ColumnNames(const UChooserTable* Table);
	static FString ColumnType(const UScriptStruct* Struct);
	static FChooserPropertyBinding* BindingOf(const FInstancedStruct& Column);
	static FString BindingText(const UChooserTable* Table, const FChooserPropertyBinding& Binding);
	static bool Bind(UChooserTable* Table, FInstancedStruct& Column, const FString& Path, FString& OutError);
	/** Follows the names to the bound property and swaps them for the ones it really has */
	static FField* Follow(const UChooserTable* Table, int32 Context, TArray<FName>& Chain, const UStruct*& OutRoot, FString& OutError);
	static bool Fits(const FString& Type, const FField* Field);
	static const UEnum* EnumOf(const FInstancedStruct& Column);

	static FString ResultText(const FInstancedStruct& Result);
	static bool ParseResult(TArray<FTable>& Tables, UChooserTable* Table, const FString& Text, FInstancedStruct& Out, FString& OutError);

	/** Property and memory of a cell, of the fallback or, with INDEX_NONE, of the value new rows get */
	static const FProperty* Cell(const FInstancedStruct& Column, int32 Row, void*& OutValue);
	static FString CellText(const FInstancedStruct& Column, const FProperty* Property, const void* Value, const UObject* Owner);
	static bool ParseCell(TArray<FTable>& Tables, UChooserTable* Table, const FInstancedStruct& Column, const FProperty* Property, void* Value, const FString& Text, FString& OutError);
	static FString EnumText(const UEnum* Enum, int64 Value);
	static bool ParseEnum(const UEnum* Enum, const FString& Text, int64& Out, FString& OutError);
};
