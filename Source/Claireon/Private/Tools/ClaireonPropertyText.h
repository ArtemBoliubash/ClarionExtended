// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

struct FPropertyBagPropertyDesc;

/** Properties of an object as 'Name = value' lines, read and written */
class FClaireonPropertyText
{
public:
	/** Lines of the editable properties that differ from Defaults, or from the defaults of the class, each starting with Indent */
	static FString Write(const UObject* Object, const FString& Indent, const TSet<FName>& Skip = {}, const UObject* Defaults = nullptr);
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
	/** 7.500000 becomes 7.5 */
	static FString ShortNumbers(const FString& Text);
	/** Name of a member as the editor shows it, without the id that user structs add */
	static FString MemberName(const FProperty* Property);
	/** Type of a property bag member: 'float', 'Actor', 'class Actor', any with '[]' */
	static FString BagTypeText(const FPropertyBagPropertyDesc& Desc);
	static bool ParseBagType(const FString& Text, FName Name, FPropertyBagPropertyDesc& Out, FString& OutError);

private:
	static void WriteProperty(const FProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out);
	static int32 FindOperator(const FString& Line);
	/** Internal names of user struct members inside of the property and the names the editor shows */
	static void CollectMemberNames(const FProperty* Property, TSet<const UStruct*>& Visited, TMap<FString, FString>& Out);
};
