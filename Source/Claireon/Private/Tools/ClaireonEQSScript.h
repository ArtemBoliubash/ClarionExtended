// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UAIGraph;
class UAIGraphNode;
class UEnvQuery;

/** EQS query as indented text, generators with their tests, read and edited in the same form */
class FClaireonEQSScript
{
public:
	/** Makes the editor graph if the asset has none */
	explicit FClaireonEQSScript(UEnvQuery* InQuery);

	/** The generators in the order they are tried, changed properties only */
	FString Write() const;
	/** Runs the script on the query of this object, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** Places the changed generators and builds the options of the query */
	void Finish();
	FString Report() const;

private:
	void WriteNode(const UAIGraphNode* Node, const FString& Indent, FString& Out) const;
	/** The generator of an option node, the test of a test node */
	static UObject* Settings(const UAIGraphNode* Node);
	static bool IsTest(const UAIGraphNode* Node);
	static FBoolProperty* EnabledProperty(const UAIGraphNode* Node);
	FString ShortId(const UAIGraphNode* Node) const;
	TArray<UAIGraphNode*> AllNodes() const;
	UAIGraphNode* FindNode(const FString& Id, FString& OutError) const;
	UClass* FindClass(const FString& Name, bool bTest, FString& OutError) const;
	bool RunNodeLine(const FClaireonTreeText::FNodeLine& Line, UAIGraphNode* Above, UAIGraphNode*& OutNode, FString& OutError);
	bool RunPropertyLine(UAIGraphNode* Node, const FString& Line, FString& OutError);
	void Remove(UAIGraphNode* Node);

	UEnvQuery* Query = nullptr;
	UAIGraph* Graph = nullptr;
	UAIGraphNode* Root = nullptr;
	/** Generators that run, first one first */
	TArray<UAIGraphNode*> Order;
	TMap<FString, UAIGraphNode*> Names;
	TArray<UAIGraphNode*> NewNodes;
	TSet<UAIGraphNode*> Moved;
	int32 ValuesSet = 0;
	int32 Removed = 0;
};
