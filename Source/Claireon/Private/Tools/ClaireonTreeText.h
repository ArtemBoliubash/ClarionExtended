// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonPropertyText.h"

/** Indented tree script: node lines, value lines under them and 'del #id' */
class FClaireonTreeText
{
public:
	/** 'Class as name at 0', 'Class #id' or '#id' */
	struct FNodeLine
	{
		FString Class;
		FString Name;
		FString Id;
		int32 Index = INDEX_NONE;
	};

	static bool ParseNodeLine(const FString& Text, FNodeLine& Out, FString& OutError);
	/** Whether a line connects an input: 'Input <- #id' */
	static bool IsLink(const FString& Text);
	/** Whether a line sends an output somewhere: 'Result -> Parameters.Name' */
	static bool IsOutLink(const FString& Text);
	/** Whether an option that works only with a script is on, the old JSON edits would pass over it */
	static bool HasScriptOption(const TSharedPtr<FJsonObject>& Arguments, FString& OutError);
	/** Whether the script is the text of another asset, 'Class #id' lines make new nodes then. Has tells if this asset has the id */
	static bool IsFromOther(const FString& Script, TFunctionRef<bool(const FString& Id)> Has);

	/** Runs the lines one by one and stops at the first error. Above is null for a line that is not indented under a node, value lines there belong to Root when it is given. With RunLink a link line is a node too, lines can be nested under it */
	template <typename NodeType>
	static bool Run(const FString& Script,
		TFunctionRef<bool(const FNodeLine& Line, const NodeType* Above, NodeType& OutNode, FString& OutError)> RunNode,
		TFunctionRef<bool(const NodeType& Node, const FString& Line, FString& OutError)> RunValue,
		TFunctionRef<bool(const FString& Id, FString& OutError)> RunDelete,
		FString& OutError, const NodeType* Root = nullptr,
		const TFunction<bool(const NodeType& Node, const FString& Line, NodeType& OutNode, FString& OutError)>& RunLink = nullptr)
	{
		struct FLevel
		{
			int32 Indent = 0;
			NodeType Node{};
		};
		TArray<FLevel> Levels;
		TArray<FString> Lines;
		Script.ParseIntoArrayLines(Lines, false);
		for (int32 Index = 0; Index < Lines.Num(); ++Index)
		{
			const FString Line = FClaireonPropertyText::CleanLine(Lines[Index]);
			const FString Text = Line.TrimStart();
			if (Text.IsEmpty())
			{
				continue;
			}
			// A tab of the indent counts as four spaces
			int32 Indent = 0;
			for (int32 Space = 0; Space < Line.Len() - Text.Len(); ++Space)
			{
				Indent += Line[Space] == TEXT('\t') ? 4 : 1;
			}
			while (Levels.Num() > 0 && Levels.Last().Indent >= Indent)
			{
				Levels.Pop();
			}
			const NodeType* Above = Levels.Num() > 0 ? &Levels.Last().Node : nullptr;

			FString Error;
			bool bOk = false;
			if (Text.StartsWith(TEXT("del #")))
			{
				bOk = RunDelete(Text.Mid(5).TrimEnd(), Error);
			}
			else if (RunLink && IsLink(Text) && (Above || Root))
			{
				FLevel Level;
				Level.Indent = Indent;
				bOk = RunLink(Above ? *Above : *Root, Text, Level.Node, Error);
				Levels.Add(Level);
			}
			else if (Text.StartsWith(TEXT("del ")) || IsLink(Text) || IsOutLink(Text) || FClaireonPropertyText::IsAssignment(Text))
			{
				const NodeType* Target = Above ? Above : Root;
				bOk = Target && RunValue(*Target, Text, Error);
				Error = Target ? Error : TEXT("a value line has to be indented under its node");
			}
			else
			{
				FNodeLine Parsed;
				FLevel Level;
				Level.Indent = Indent;
				bOk = ParseNodeLine(Text, Parsed, Error) && RunNode(Parsed, Above, Level.Node, Error);
				Levels.Add(Level);
			}
			if (!bOk)
			{
				OutError = FString::Printf(TEXT("script line %d: %s"), Index + 1, *Error);
				return false;
			}
		}
		return true;
	}
};
