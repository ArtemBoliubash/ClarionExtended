// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "MetasoundFrontendDocument.h"
#include "MetasoundFrontendDocumentBuilder.h"
#include "Tools/ClaireonTreeText.h"

/** MetaSound graph as text, read and edited in the same form */
class FClaireonMetaSoundScript
{
public:
	/** Asset is a MetaSound Source or Patch, Builder edits its document */
	FClaireonMetaSoundScript(UObject* Asset, FMetaSoundFrontendDocumentBuilder& Builder);

	/** Inputs, variables, all nodes with the links into them, sources first, and the outputs */
	FString Write() const;
	/** Runs the script, stops at the first error. Links are made last, so the order of the nodes is free */
	bool Run(const FString& Script, FString& OutError);
	/** Gives new nodes a place left of what they feed */
	void PlaceNew();
	/** What the script did and the ids of new nodes */
	FString Report() const;

private:
	/** 'Pin <- #Node.Pin', Node is not set for a link of the graph itself */
	struct FLink
	{
		FGuid Node;
		FString Pin;
		FString Source;
	};

	void WriteNode(const FMetasoundFrontendNode& Node, FString& Out) const;
	/** Where the data of an input comes from, reroutes are passed */
	FString SourceText(const FGuid& Node, const FGuid& Vertex) const;
	bool RunNode(const FClaireonTreeText::FNodeLine& Line, FGuid& OutNode, FString& OutError);
	bool RunValue(const FGuid& Node, const FString& Line, FString& OutError);
	/** 'Inputs.Name:Type = value', 'Outputs.Name:Type', 'Variables.Name:Type = value' and the lines that delete them */
	bool RunMember(const FString& Line, FString& OutError);
	bool AddMember(const FString& Kind, FName Name, FName Type, FString& OutError);
	bool RunLink(const FLink& Link, FString& OutError);
	/** Output that a link starts at, makes the node that shows an input or variable next to its user */
	bool FindSource(const FString& Text, const FGuid& User, FMetasoundFrontendVertexHandle& Out, FString& OutError);
	/** Removes reroutes and shown inputs and variables that feed nothing any more */
	void RemoveUnused(FGuid Node);
	bool Remove(const FString& Id, FString& OutError);

	const FMetasoundFrontendNode* Find(const FString& Id, FString& OutError) const;
	/** Comment box with the id or the name of the script, not valid when there is none */
	FGuid FindComment(const FString& Id) const;
	/** Nodes whose corner is inside the box */
	TArray<FGuid> NodesIn(const FMetaSoundFrontendGraphComment& Comment) const;
	/** 'Nodes = #id, #id' of a comment, the box goes around them once they have their place */
	bool SetNodes(const FGuid& Comment, const FString& Text, FString& OutError);
	const FMetasoundFrontendVertex* FindPin(const TArray<FMetasoundFrontendVertex>& Pins, const FString& Name) const;
	EMetasoundFrontendClassType ClassType(const FMetasoundFrontendNode& Node) const;
	/** Whether the node only shows an input, a variable or a wire */
	bool IsHidden(const FMetasoundFrontendNode& Node) const;
	bool IsTemplate(const FMetasoundFrontendNode& Node, const FMetasoundFrontendClassName& Name) const;
	FString ClassText(const FMetasoundFrontendClass& Class) const;
	bool FindClass(const FString& Text, FMetasoundFrontendClass& OutClass, FString& OutError) const;
	/** Nodes that are not hidden and feed this one */
	TArray<const FMetasoundFrontendNode*> SourcesOf(const FMetasoundFrontendNode& Node) const;
	/** Cuts the type off 'Name:Type', both can have a ':' */
	static void SplitType(FString& Name, FString& OutType);
	/** Full name of an input, output or variable, a space at its end can be left out */
	FName FindMember(const FString& Kind, const FString& Name) const;
	/** Whether an interface brought the input or output */
	bool IsFromInterface(FName Name, bool bInput) const;
	const FMetasoundFrontendGraph& Graph() const;

	static FString Id(const FGuid& Node);
	/** The pin with the data, nodes of a variable have a second one that orders them */
	static const FMetasoundFrontendVertex& ValuePin(const TArray<FMetasoundFrontendVertex>& Pins);
	static FString PinNames(const TArray<FMetasoundFrontendVertex>& Pins);
	static FString LiteralText(const FMetasoundFrontendLiteral& Literal, FName Type);
	static bool ParseLiteral(const FString& Text, FName Type, FMetasoundFrontendLiteral& Out, FString& OutError);
	static FVector2D Place(const FMetasoundFrontendNode& Node);

	UObject* Asset = nullptr;
	FMetaSoundFrontendDocumentBuilder& Builder;
	TMap<FString, FGuid> Names;
	TArray<FGuid> NewNodes;
	TArray<FLink> Links;
	TArray<FLink> BoxLines;
	TArray<FGuid> NewComments;
	TMap<FGuid, TArray<FGuid>> Boxes;
	int32 ValuesSet = 0;
	int32 LinksMade = 0;
	int32 Removed = 0;
};
