// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UMaterial;
class UMaterialExpression;
class UMaterialExpressionComment;
class UMaterialExpressionNamedRerouteUsage;
class UMaterialFunction;
struct FExpressionInput;
struct FMaterialExpressionCollection;

/** Graph of a material or a material function as text, read and edited in the same form */
class FClaireonMaterialScript
{
public:
	/** Asset is a material or a material function, or a copy of one that takes the errors of a script */
	explicit FClaireonMaterialScript(UObject* Asset);

	/** Changed properties, connected outputs and all expressions with the links into them */
	FString Write() const;
	/** Runs the script, stops at the first error. Links are made last, so the order of the expressions is free */
	bool Run(const FString& Script, FString& OutError);
	/** Gives new expressions a place left of what they feed */
	void PlaceNew();
	/** What the script did and the names of new expressions */
	FString Report() const;
	/** A copy without shaders */
	static UObject* MakeCopy(UObject* Asset);
	/** Sets a value of the asset itself, it is compiled once at the end and not here */
	static bool SetAssetValue(UObject* Asset, const FString& Line, FString& OutError);

private:
	/** 'Input <- #Source.Output' of an expression, or of the material when Target is null */
	struct FLink
	{
		UMaterialExpression* Target = nullptr;
		FString Input;
		FString Source;
	};

	/** An input with the name it has in the text */
	struct FInputPin
	{
		FExpressionInput* Input = nullptr;
		FString Name;
	};

	void WriteExpression(UMaterialExpression* Expression, FString& Out) const;
	void WriteLinks(UMaterialExpression* Expression, const FString& Indent, FString& Out) const;
	bool RunNode(const FClaireonTreeText::FNodeLine& Line, UMaterialExpression*& OutExpression, FString& OutError);
	bool RunValue(UMaterialExpression* Expression, const FString& Line, FString& OutError);
	bool RunLink(const FLink& Link, FString& OutError);
	bool Remove(const FString& Id, FString& OutError);
	/** 'Nodes = #Tint, #Color' of a comment box */
	bool SetNodes(UMaterialExpressionComment* Comment, const FString& Names, FString& OutError);
	TArray<UMaterialExpression*> NodesIn(const UMaterialExpressionComment* Comment) const;
	/** 'Attributes = BaseColor, Normal' of the nodes that get or set material attributes */
	bool SetAttributes(UMaterialExpression* Expression, const FString& Line, FString& OutError);
	static TArray<FGuid>* AttributesOf(UMaterialExpression* Expression);

	FMaterialExpressionCollection& Collection() const;
	UMaterialExpression* Find(const FString& Id) const;
	/** Inputs of an expression, or of the material for null */
	TArray<FInputPin> Inputs(UMaterialExpression* Expression) const;
	static FString Id(const UObject* Expression);
	/** Changed values, without objects that belong to the asset and without links inside of structs, they have lines of their own */
	FString Values(const UObject* Object, const FString& Indent) const;
	static FString OutputName(UMaterialExpression* Expression, int32 Index);
	static FIntPoint Size(UMaterialExpression* Expression);

	UObject* Owner = nullptr;
	UMaterial* Material = nullptr;
	UMaterialFunction* Function = nullptr;
	TArray<UMaterialExpression*> NewExpressions;
	TArray<UMaterialExpressionComment*> NewComments;
	/** Comment boxes that get a new size around these expressions */
	TMap<UMaterialExpressionComment*, TArray<UMaterialExpression*>> Boxes;
	/** 'Nodes' lines, they can name expressions of a later line */
	TArray<FLink> NodeLines;
	TArray<FLink> Links;
	int32 ValuesSet = 0;
	int32 LinksMade = 0;
	int32 Removed = 0;
};
