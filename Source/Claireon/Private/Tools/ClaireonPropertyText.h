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
	/** Runs 'Path = value', 'Path += value' (adds an array element), 'del Path[2]' or 'move Path[2] to 0'. 'Path[N].Member = value' with N one past the end adds the element, 'Path["Key"]' is a value of a map */
	static bool Apply(UObject* Object, const FString& Line, FString& OutError, bool bNotify = true);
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
	/** Whether the lines have the property: those of the details panel and the objects that camera graphs show */
	static bool IsShown(const FProperty* Property);
	/** Value with an optional variable that drives it */
	static bool IsCameraParameter(const FStructProperty* Property);
	/** An editable member that differs from Default, every element of a fixed array on its own */
	static void WriteMember(const FProperty* Property, const FString& Path, const void* Container, const void* Default, const UObject* Owner, const FString& Indent, FString& Out);
	static void WriteProperty(const FProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out);
	/** The members of a struct value, each with its path */
	static void WriteMembers(const FStructProperty* Property, const FString& Path, const void* Value, const void* Default, const UObject* Owner, const FString& Indent, FString& Out);
	/** Whether the value holds objects that live inside of its owner */
	static bool HasInner(const FProperty* Property, const void* Value);
	/** Whether the lines of the editable members say all that is in the struct */
	static bool CanSplit(const FStructProperty* Property, const void* Value, const void* Default);
	/** Text of a map key for a path, empty when a path cannot have it */
	static FString KeyText(const FMapProperty* Property, const void* Key);
	/** Changes the value without telling the object. OutLeaf is the property that was set */
	static bool Change(UObject* Object, const FString& Line, const FProperty*& OutLeaf, FString& OutError);
	static int32 FindOperator(const FString& Line);
	/** Internal names of user struct members inside of the property and the names the editor shows */
	static void CollectMemberNames(const FProperty* Property, TSet<const UStruct*>& Visited, TMap<FString, FString>& Out);
};
