// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class FJsonObject;
class FJsonValue;
class UBlueprint;
class UEdGraph;

/** Turns the expressions and statement blocks of an edit script into node, default and link entries */
class FClaireonScriptBlocks
{
public:
	struct FLine
	{
		int32 Number = 0;
		int32 Indent = 0;
		FString Text;
	};

	FClaireonScriptBlocks(const UBlueprint* InBlueprint, const UEdGraph* InGraph,
		TArray<TSharedPtr<FJsonValue>>& InNodes, TArray<TSharedPtr<FJsonValue>>& InDefaults, TArray<TSharedPtr<FJsonValue>>& InConnections);

	/** Names the script gives to nodes, the graph does not know them yet */
	TSet<FString> NodeIds;

	/** True for a line that opens a statement block, as "event Hit(Amount: float):" */
	static bool IsBlockHeader(const FString& Line);
	/** True when the right side of "pin <- text" is an expression and not a plain list of pins */
	bool IsExpression(const FString& Text) const;
	/** True when the pin of the graph is fed by this very expression already */
	bool IsUnchanged(const FString& Text, const FString& Node, const FString& Pin) const;
	/** Feeds an expression into an input pin */
	bool Assign(const FString& Text, const FString& Node, const FString& Pin, int32 LineNumber);
	/** Builds a block, the first line is its header */
	bool Build(const TArray<FLine>& Lines);

	FString Error;
	int32 ErrorLine = 0;

private:
	enum class EToken : uint8 { Name, Number, String, Symbol, End };
	struct FToken
	{
		EToken Kind = EToken::End;
		FString Text;
		bool bSpaceBefore = false;
	};
	/** What an expression gives: a literal, a name still to be read or an output pin */
	struct FValue
	{
		enum class EKind : uint8 { Literal, Name, Pin } Kind = EKind::Literal;
		FString Text;
		FString Node;
		FString Pin;
		const FProperty* Type = nullptr;
		UClass* Class = nullptr;
		const UScriptStruct* Struct = nullptr;
	};
	struct FExecEnd
	{
		FString Node;
		FString Pin;
	};

	bool Fail(const FString& Message);
	static bool Lex(const FString& Text, TArray<FToken>& OutTokens, FString& OutError);
	bool IsSymbol(const TCHAR* Text) const;
	bool TakeSymbol(const TCHAR* Text);
	bool TakeWord(const TCHAR* Text);
	bool Expect(const TCHAR* Text);
	bool AtEnd() const;
	bool IsNodeRef(const FString& Name) const;
	/** Node of the graph with this GUID or GUID prefix */
	const UEdGraphNode* FindGraphNode(const FString& Id) const;
	const FProperty* FindProperty(const FString& Name) const;
	static UClass* ClassOf(const FProperty* Property);
	/** Finds the function a call names, a bare name is looked up in the Blueprint and the Kismet libraries */
	const UFunction* FindFunction(const FString& ClassName, const FString& Name) const;

	bool ParseOr(FValue& Out);
	bool ParseAnd(FValue& Out);
	bool ParseLogic(FValue& Out, const TCHAR* Word, const TCHAR* Symbol, const TCHAR* Function, bool (FClaireonScriptBlocks::*Next)(FValue&));
	bool ParseCompare(FValue& Out);
	bool ParseSum(FValue& Out);
	bool ParseProduct(FValue& Out);
	bool ParseUnary(FValue& Out);
	bool ParsePostfix(FValue& Out);
	bool ParseCall(const UFunction* Function, const FString& Name, const FValue* Target, FValue& Out);
	bool ParseCast(FValue& Out);
	bool ReadMember(const FValue& Base, const FString& Name, FValue& Out);
	bool MakeOperator(const FString& Symbol, const FValue& A, const FValue& B, FValue& Out);

	FString AddNode(const TSharedRef<FJsonObject>& Spec);
	void AddLink(const FString& From, const FString& FromPin, const FString& To, const FString& ToPin);
	bool Feed(const FValue& Value, const FString& Node, const FString& Pin, const FProperty* Type);
	/** Puts a node at the end of the exec chain */
	bool AddExec(const FString& Node, const TCHAR* InPin = TEXT("execute"), const TCHAR* OutPin = TEXT("then"));
	void Rename(const FString& From, const FString& To);

	bool Header(const FLine& Line);
	bool Body(int32 ParentIndent);
	bool Statement();
	bool If(int32 Indent);
	bool For();
	bool While();
	bool Return();
	bool LoadLine(int32 Index);

	const UBlueprint* Blueprint;
	const UEdGraph* Graph;
	TArray<TSharedPtr<FJsonValue>>& Nodes;
	TArray<TSharedPtr<FJsonValue>>& Defaults;
	TArray<TSharedPtr<FJsonValue>>& Connections;

	TArray<FToken> Tokens;
	int32 At = 0;
	TArray<FLine> Lines;
	int32 LineIndex = 0;
	int32 CurrentLine = 0;
	int32 NextId = 0;
	bool bInBlock = false;
	bool bResultUsed = false;
	TArray<FExecEnd> Flow;
	/** Exec inputs an 'after' block was put in front of */
	TArray<FExecEnd> OldNext;
	TArray<FString> LoopStack;
	TMap<FString, FValue> Scope;
};
