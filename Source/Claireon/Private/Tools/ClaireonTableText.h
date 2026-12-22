// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "StructUtils/InstancedStruct.h"
#include "UObject/Object.h"
#include "ClaireonTableText.generated.h"

class UDataTable;
class UStringTable;

/** Holds one table row while script lines change it */
UCLASS(Transient)
class UClaireonTableRow : public UObject
{
	GENERATED_BODY()

public:
	UPROPERTY(EditAnywhere, Category = "Row")
	FInstancedStruct Row;
};

/** Data Tables as 'row Name' blocks and String Tables as 'Key = "text"' lines */
class FClaireonTableText
{
public:
	using FLines = TArray<TPair<int32, FString>>;

	static bool IsTable(const UObject* Asset);
	/** Filter keeps only the rows or strings that have this text */
	static FString Write(const UObject* Asset, const FString& Filter);
	/** With bCheckOnly a String Table is not changed, a Data Table has to be a copy */
	static bool Run(UObject* Asset, const FLines& Lines, bool bCheckOnly, FString& OutError);

private:
	static FString WriteRows(const UDataTable* Table, const FString& Filter);
	static FString WriteStrings(const UStringTable* Table, const FString& Filter);
	static bool RunRows(UDataTable* Table, const FLines& Lines, FString& OutError);
	static bool RunStrings(UStringTable* Table, const FLines& Lines, bool bCheckOnly, FString& OutError);
	static void StoreRow(UDataTable* Table, FName Name, UClaireonTableRow* Holder);
	static FString Columns(const UScriptStruct* Struct);
	static bool SplitString(const FString& Line, FString& OutKey, FString& OutText);
};
