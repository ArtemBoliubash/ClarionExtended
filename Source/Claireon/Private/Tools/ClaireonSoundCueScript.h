// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class USoundCue;
class USoundNode;

/** Sound Cue as indented text from the output to the wave players, read and edited in the same form */
class FClaireonSoundCueScript
{
public:
	explicit FClaireonSoundCueScript(USoundCue* InCue);

	/** The nodes, changed properties only. A node with several parents is written once, the others link to it */
	FString Write() const;
	/** Runs the script on the cue of this object, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** Places the changed nodes and links the graph as the sound nodes are */
	void Finish();
	FString Report() const;

private:
	void WriteNode(const USoundNode* Node, const FString& Indent, int32 Input, TSet<const USoundNode*>& Written, FString& Out) const;
	FString ShortId(const USoundNode* Node) const;
	USoundNode* FindNode(const FString& Id, FString& OutError) const;
	bool RunNodeLine(const FClaireonTreeText::FNodeLine& Line, UObject* Above, UObject*& OutNode, FString& OutError);
	/** 'Input[1] <- #id' */
	bool RunLinkLine(UObject* Node, const FString& Line, FString& OutError);
	/** Above is a node or the cue itself, which stands for its output */
	bool Connect(UObject* Above, USoundNode* Node, int32 Index, FString& OutError);
	/** Cuts the node from all it plays into, an input that is not needed goes away */
	void Detach(USoundNode* Node);
	bool IsUnder(const USoundNode* Node, const USoundNode* Top) const;
	void Place(USoundNode* Node, const UEdGraphNode* Right, int32 Row);

	USoundCue* Cue = nullptr;
	TMap<FString, USoundNode*> Names;
	/** What each node line of the first pass was, values run in the second one */
	TArray<UObject*> LineNodes;
	TArray<USoundNode*> NewNodes;
	TSet<USoundNode*> Moved;
	int32 ValuesSet = 0;
	int32 Removed = 0;
};
