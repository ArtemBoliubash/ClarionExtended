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
class UMaterialExpressionComposite;
class UMaterialExpressionPinBase;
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
		/** Expression that holds the input, for a pin of a composite the reroute behind it */
		UMaterialExpression* Node = nullptr;
	};

	/** A pin of a composite, 'Result' is seen outside of it and 'Inputs.Color' inside */
	struct FCompositePin
	{
		UMaterialExpressionComposite* Composite = nullptr;
		bool bOutput = false;
		FString Name;
	};

	void WriteExpression(UMaterialExpression* Expression, FString& Out) const;
	void WriteLinks(UMaterialExpression* Expression, const FString& Indent, FString& Out) const;
	bool RunNode(const FClaireonTreeText::FNodeLine& Line, UMaterialExpression*& OutExpression, FString& OutError);
	bool RunValue(UMaterialExpression* Expression, const FString& Line, FString& OutError);
	bool RunLink(const FLink& Link, FString& OutError);
	/** Whether the source of a link is one output and not math like '#Color.RGB * 2' */
	bool IsPlain(const FString& Source) const;
	/** Makes the expressions of math, the result is a number or the name of an output */
	bool ParseMath(const FString& Text, int32& At, int32 Level, FString& Out, FString& OutError);
	bool ParseMathValue(const FString& Text, int32& At, FString& Out, FString& OutError);
	/** Channels like '.xy' that are no output of the expression get a mask */
	bool IsSwizzle(const FString& Name, const FString& Channels) const;
	bool ParseMathAtom(const FString& Text, int32& At, FString& Out, FString& OutError);
	bool ParseMathCall(const FString& Text, int32& At, const FString& Name, FString& Out, FString& OutError);
	/** Gives an input a number or an output */
	void Feed(UMaterialExpression* Expression, const FString& Input, const FString& Value);
	UMaterialExpression* MakeMathNode(const FString& Class, FString& OutError);
	bool Remove(const FString& Id, FString& OutError);
	/** 'Nodes = #Tint, #Color' of a comment box */
	bool SetNodes(UMaterialExpressionComment* Comment, const FLink& Line, FString& OutError);
	TArray<UMaterialExpression*> NodesIn(const UMaterialExpressionComment* Comment) const;
	/** Expressions named in a list, with the current ones for 'Nodes += #Tint' */
	bool ParseNodes(const FLink& Line, TArray<UMaterialExpression*> Current, TArray<UMaterialExpression*>& OutNodes, FString& OutError) const;

	/** The composite pin a reroute stands for, without a composite when it is a plain reroute */
	FCompositePin PinOf(const UMaterialExpression* Expression) const;
	static FString PinName(const UMaterialExpressionPinBase* Base, int32 Index);
	/** Expressions without the parts of composites */
	TArray<UMaterialExpression*> Shown() const;
	/** The composite of a pin, any other expression itself */
	UMaterialExpression* NodeOf(UMaterialExpression* Expression) const;
	void MakePinBases(UMaterialExpressionComposite* Composite);
	UMaterialExpression* AddPin(UMaterialExpressionComposite* Composite, bool bOutput, FName Name);
	/** 'Inputs = Color, Amount', a pin that stays keeps its links */
	void SetPins(UMaterialExpressionComposite* Composite, bool bOutput, const FString& Line);
	/** 'Nodes = #Tint, #Color' of a composite */
	bool SetMembers(UMaterialExpressionComposite* Composite, const FLink& Line, FString& OutError);
	/** Takes the nodes of a composite out and joins their links */
	void Expand(UMaterialExpressionComposite* Composite);
	/** Links between a composite and the graph around it go through pins, missing ones are made */
	void Route();
	void Discard(UMaterialExpression* Expression);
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
	/** New expressions and those that came into another graph */
	TArray<UMaterialExpression*> ToPlace;
	TArray<FString> NewPins;
	TArray<UMaterialExpressionComment*> NewComments;
	using FBoxes = TMap<UMaterialExpressionComment*, TArray<UMaterialExpression*>>;
	/** Comment boxes that get a new size around these expressions */
	FBoxes Boxes;
	/** Whether a box is smaller and has nothing but nodes of the other one */
	static bool IsInside(const TArray<UMaterialExpression*>& Inner, const TArray<UMaterialExpression*>& Outer);
	/** The place of a box around its nodes and the boxes inside of it */
	static FIntRect BoxRect(const FBoxes& Groups, UMaterialExpressionComment* Comment);
	struct FUser
	{
		/** Null for the material itself */
		UMaterialExpression* Expression = nullptr;
		int32 Pin = 0;
	};
	using FUsers = TMap<UMaterialExpression*, TArray<FUser>>;
	/** Places new boxes like nodes, so that they have no other nodes in them */
	void SeparateBoxes(const FUsers& Users);
	/** The same for the nodes of one box or of one graph */
	void SeparateNodes(const TArray<UMaterialExpression*>& Nodes, const FUsers& Users);
	/** 'Nodes' lines, they can name expressions of a later line */
	TArray<FLink> NodeLines;
	TArray<FLink> Links;
	int32 ValuesSet = 0;
	int32 LinksMade = 0;
	int32 Removed = 0;
};
