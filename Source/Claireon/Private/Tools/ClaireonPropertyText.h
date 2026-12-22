// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

/** Properties of an object as 'Name = value' lines, read and written */
class FClaireonPropertyText
{
public:
	/** Lines of the editable properties that differ from the defaults of the class, each starting with Indent */
	static FString Write(const UObject* Object, const FString& Indent, const TSet<FName>& Skip = {});
	/** The same for a struct. Names that Shadow has too get ShadowPrefix */
	static FString WriteStruct(const UScriptStruct* Struct, const void* Data, const UObject* Owner, const FString& Indent, const TSet<FName>& Skip = {}, const UStruct* Shadow = nullptr, const FString& ShadowPrefix = FString());
	/** One whole value as 'Path = value' */
	static void WriteValue(const FProperty* Property, const FString& Path, const void* Value, const UObject* Owner, const FString& Indent, FString& Out);
	/** Whether a script line sets a property: 'Path = value' or 'Path += value' */
	static bool IsAssignment(const FString& Line);
	/** Runs 'Path = value', 'Path += value' (adds an array element) or 'del Path[2]' */
	static bool Apply(UObject* Object, const FString& Line, FString& OutError);
	/** Cuts a '#' comment, quotes and brackets keep theirs */
	static FString CleanLine(const FString& Line);

private:
	static void WriteProperty(const FProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out);
	/** 7.500000 becomes 7.5 */
	static FString ShortNumbers(const FString& Text);
	static int32 FindOperator(const FString& Line);
};
