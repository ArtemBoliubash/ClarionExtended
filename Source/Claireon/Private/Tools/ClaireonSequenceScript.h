// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "Tools/ClaireonTreeText.h"

class UBlueprint;
class UK2Node;
class UMovieScene;
class UMovieSceneSection;
class UMovieSceneSequence;
class UMovieSceneTrack;
class UScriptStruct;
class UWidgetBlueprint;
class UWidgetTree;
struct FFrameNumber;
struct FMovieSceneChannel;
struct FMovieSceneEvent;

/** Sequence as indented text, read and edited in the same form */
class FClaireonSequenceScript
{
public:
	/** InOriginal is the asset when InSequence is a copy to check a script on */
	explicit FClaireonSequenceScript(UMovieSceneSequence* InSequence, UMovieSceneSequence* InOriginal = nullptr);

	/** Has to be set for a widget animation, its bindings are widgets of the tree */
	void SetWidgets(UWidgetBlueprint* InBlueprint, UWidgetTree* InTree);
	/** Copy with the same ids that a script can be checked on */
	static UMovieSceneSequence* MakeCopy(const UMovieSceneSequence* Original);

	/** The sequence, changed values only. A channel with more keys than MaxKeys is only counted, 0 shows all */
	FString Write(int32 MaxKeys = 0) const;
	/** Runs the script, stops at the first error */
	bool Run(const FString& Script, FString& OutError);
	/** Compiles the events and tells the open editor about the changes */
	void Finish();
	/** What the script did and the ids of new parts */
	FString Report() const;
	static bool IsNumber(const FString& Text);

private:
	/** A binding, a track or a section, all empty for the sequence itself */
	struct FPlace
	{
		FGuid Binding;
		UMovieSceneTrack* Track = nullptr;
		UMovieSceneSection* Section = nullptr;

		bool IsRoot() const { return !Track && !Binding.IsValid(); }
		bool IsBinding() const { return !Track && Binding.IsValid(); }
		bool IsTrack() const { return Track && !Section; }
	};
	/** A row of keys, Name is empty when the section has only one */
	struct FChannel
	{
		FMovieSceneChannel* Data = nullptr;
		UScriptStruct* Struct = nullptr;
		FString Name;
	};

	TArray<FPlace> All() const;
	bool Find(const FString& Text, FPlace& Out, FString& OutError) const;
	/** All digits of the id */
	FString FullId(const FPlace& Place) const;
	/** As many digits as it takes to be the only one */
	FString ShortId(const FPlace& Place) const;
	FString BindingName(const FGuid& Binding) const;
	/** 'Possessable:Class', 'Spawnable:Class', or the class of a track or a section without 'MovieScene' */
	FString KindText(const FPlace& Place) const;
	static FString ClassText(const UClass* Class);
	FGuid ParentOf(const FGuid& Binding) const;
	UBlueprint* Director() const;

	void WriteBinding(const FGuid& Binding, const FString& Indent, FString& Out) const;
	void WriteTrack(const FPlace& Place, const FString& Indent, FString& Out) const;
	void WriteSection(const FPlace& Place, const FString& Indent, FString& Out) const;
	/** 'Level:Actor' for a binding to an actor of a level, or the name of its component */
	FString BoundText(const FGuid& Binding) const;
	/** The object a spawnable is made from, null for a possessable */
	UObject* TemplateOf(const FGuid& Binding) const;
	/** A component of the actor that a binding stands for, OutActor stays null when it is not loaded */
	UObject* FindComponent(const FGuid& Actor, const FString& Name, UObject*& OutActor) const;

	/** Frames of the display rate, with a fraction when the key is between two of them */
	FString FrameText(FFrameNumber Frame) const;
	bool ParseFrame(const FString& Text, FFrameNumber& Out, FString& OutError) const;
	FString RangeText(const TRange<FFrameNumber>& Range) const;
	bool ParseRange(const FString& Text, TRange<FFrameNumber>& Out, FString& OutError) const;

	static TArray<FChannel> Channels(UMovieSceneSection* Section);
	/** The array with this meta key, KeyTimes or KeyValues */
	static const FArrayProperty* KeyArray(const UScriptStruct* Struct, const TCHAR* Meta);
	FString KeysText(const FChannel& Channel, UMovieSceneSection* Section) const;
	/** Empty when the channel has no default value */
	FString DefaultText(const FChannel& Channel, UMovieSceneSection* Section) const;
	static FString InfinityText(const FChannel& Channel);
	FString ValueText(const FProperty* Property, const void* Value, const FChannel& Channel, UMovieSceneSection* Section) const;
	FString EventText(FMovieSceneEvent& Event, UMovieSceneSection* Section) const;
	bool ParseValue(const FProperty* Property, void* Value, const FString& Text, const FChannel& Channel, UMovieSceneSection* Section, FString& OutError);
	bool ParseEvent(const FString& Text, FMovieSceneEvent& Event, UMovieSceneSection* Section, FString& OutError);

	bool RunNodeLine(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& OutError);
	bool MakeBinding(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& OutError);
	bool MakeTrack(const FString& Class, const FPlace* Above, FPlace& Out, FString& OutError);
	bool MakeSection(const FString& Class, const FPlace& Above, FPlace& Out, FString& OutError);
	bool RunValue(const FPlace& Place, const FString& Line, FString& OutError);
	bool RunRootValue(const FString& Name, const FString& Value, FString& OutError);
	bool RunBindingValue(const FPlace& Place, const FString& Line, const FString& Name, const FString& Value, FString& OutError);
	bool RunTrackValue(const FPlace& Place, const FString& Line, const FString& Name, const FString& Value, FString& OutError);
	bool RunSectionValue(const FPlace& Place, const FString& Line, const FString& Name, const FString& Value, bool bAdd, FString& OutError);
	/** Sets the keys of a channel, or adds to them */
	bool RunKeys(const FChannel& Channel, UMovieSceneSection* Section, const FString& Keys, bool bAdd, FString& OutError);
	bool RemoveKey(const FChannel& Channel, UMovieSceneSection* Section, const FString& Frame, FString& OutError);
	/** Writes changed channel data back, so its key handles are made anew */
	static void Store(const FChannel& Channel, UMovieSceneSection* Section, const void* From);
	/** Makes the channels of a new parameter, 'Tint.R' is a color, 'Offset.X' a vector */
	/** 'Lights/Key' of the folder that shows a binding or a track, empty without one */
	FString FolderText(const FPlace& Place) const;
	bool SetFolder(const FPlace& Place, const FString& Path, FString& OutError);
	/** '30: "Door" | 60: "Cut" fence' */
	FString MarksText() const;
	bool SetMarks(const FString& Text, FString& OutError);
	bool AddParameter(UMovieSceneSection* Section, const FString& Channel);
	bool Bind(const FGuid& Binding, const FString& Actors, FString& OutError);
	bool BindComponent(const FGuid& Binding, const FString& Name, FString& OutError);
	/** 'Title', 'Title.Slot' or 'self' */
	bool BindWidget(const FGuid& Binding, const FString& Name, FString& OutError);
	bool Remove(const FString& Text, FString& OutError);
	void RemoveBinding(const FGuid& Binding);
	/** Spawnables without a spawn track get one, a property track has to name its property */
	bool Complete(FString& OutError);

	/** 'Name' and the text behind the first '=' or '+=' */
	static void SplitLine(const FString& Line, FString& OutName, FString& OutValue, bool& bOutAdd);
	/** Splits at a sign outside of quotes and brackets */
	static TArray<FString> SplitOutside(const FString& Text, TCHAR Sign);
	/** Text in quotes with escaped quotes, and back */
	static FString Quote(const FString& Text);
	static FString Unquote(const FString& Text);
	static bool IsPlain(const FString& Name);

	UMovieSceneSequence* Sequence = nullptr;
	UMovieSceneSequence* Original = nullptr;
	UMovieScene* Scene = nullptr;
	UWidgetBlueprint* WidgetBlueprint = nullptr;
	UWidgetTree* WidgetTree = nullptr;
	mutable TArray<FString> Ids;
	mutable int32 KeyLimit = 0;
	TMap<FString, FPlace> Names;
	TArray<FPlace> New;
	/** The script is the text of another asset, see FClaireonTreeText::IsFromOther */
	bool bFromOther = false;
	TArray<FString> NewEvents;
	TArray<FString> NewParameters;
	TSet<FString> Repeated;
	FString NewEventGraph;
	bool bEvents = false;
	int32 ValuesSet = 0;
	int32 Removed = 0;
};
