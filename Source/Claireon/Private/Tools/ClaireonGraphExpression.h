// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"

class UEdGraphNode;
class UEdGraphPin;
class UFunction;
struct FEdGraphPinType;

/** Writes the pure nodes behind an input pin as one expression, in the form an edit script reads */
class FClaireonGraphExpression
{
public:
	/** The expression that feeds the pin, empty when its source has to stay a node of its own. OutNodes gets the nodes the expression stands for */
	static FString OfPin(const UEdGraphPin* Input, TArray<UEdGraphNode*>& OutNodes);
	/** Short id of a node, 8 hex digits unless two nodes of the graph share them */
	static FString NodeId(const UEdGraphNode* Node);
	/** Pin type as the script writes it, as in Amount:float */
	static FString TypeName(const FEdGraphPinType& Type);

private:
	enum EPrecedence { Or, And, Compare, Sum, Product, Unary, Postfix };

	static bool IsIdentifier(const FString& Text);
	/** Follows the only wire of an input, through reroute nodes with one wire each */
	static const UEdGraphPin* FindSource(const UEdGraphPin* Input, TArray<UEdGraphNode*>& OutNodes);
	/** Writes a wired or a literal input */
	static bool WriteInput(const UEdGraphPin* Input, int32 Level, FString& Out, TArray<UEdGraphNode*>& OutNodes);
	static bool WriteLiteral(const UEdGraphPin* Input, FString& Out);
	/** Writes the node that owns the output, false when the script has no expression for it */
	static bool WriteNode(const UEdGraphPin* Output, int32 Level, FString& Out, TArray<UEdGraphNode*>& OutNodes);
	static bool WriteOperator(const TCHAR* Symbol, int32 Own, int32 Level, const TArray<const UEdGraphPin*>& Inputs, FString& Out, TArray<UEdGraphNode*>& OutNodes);
	static bool WriteCall(const class UK2Node_CallFunction* Call, const UFunction* Function, const TArray<const UEdGraphPin*>& Inputs, FString& Out, TArray<UEdGraphNode*>& OutNodes);
};
