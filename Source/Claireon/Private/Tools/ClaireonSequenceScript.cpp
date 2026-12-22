// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonSequenceScript.h"
#include "GenericPlatform/GenericPlatformHttp.h"
#include "Tools/ClaireonPropertyText.h"
#include "Tools/ClaireonPropertyUtils.h"
#include "Tools/ClaireonSequenceHelpers.h"
#include "ClaireonNameResolver.h"

#include "Animation/WidgetAnimation.h"
#include "Bindings/MovieSceneCustomBinding.h"
#include "Blueprint/WidgetTree.h"
#include "Bindings/MovieSceneSpawnableBinding.h"
#include "Channels/MovieSceneChannelProxy.h"
#include "Channels/MovieSceneDoubleChannel.h"
#include "Channels/MovieSceneFloatChannel.h"
#include "Channels/MovieSceneObjectPathChannel.h"
#include "Components/ActorComponent.h"
#include "Components/PanelSlot.h"
#include "Components/Widget.h"
#include "Editor.h"
#include "EngineUtils.h"
#include "ILevelSequenceEditorToolkit.h"
#include "ISequencer.h"
#include "K2Node_CustomEvent.h"
#include "K2Node_FunctionEntry.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/Crc.h"
#include "Misc/PackageName.h"
#include "MovieScene.h"
#include "MovieSceneBindingReferences.h"
#include "MovieSceneDirectorBlueprintUtils.h"
#include "MovieSceneEventUtils.h"
#include "MovieSceneFolder.h"
#include "MovieSceneNameableTrack.h"
#include "MovieSceneObjectBindingID.h"
#include "MovieScenePossessable.h"
#include "MovieSceneSection.h"
#include "MovieSceneSequence.h"
#include "MovieSceneSequenceEditor.h"
#include "MovieSceneSpawnable.h"
#include "MovieSceneTimeHelpers.h"
#include "MovieSceneTrack.h"
#include "Sections/MovieSceneActorReferenceSection.h"
#include "Sections/MovieSceneAudioSection.h"
#include "Sections/MovieSceneComponentMaterialParameterSection.h"
#include "Sections/MovieSceneEventSectionBase.h"
#include "Sections/MovieSceneParameterSection.h"
#include "Sound/SoundBase.h"
#include "Subsystems/AssetEditorSubsystem.h"
#include "Tracks/MovieSceneByteTrack.h"
#include "Tracks/MovieSceneCameraCutTrack.h"
#include "Tracks/MovieSceneEnumTrack.h"
#include "Tracks/MovieSceneEventTrack.h"
#include "Tracks/MovieSceneFadeTrack.h"
#include "Tracks/MovieScenePropertyTrack.h"
#include "Tracks/MovieSceneSlomoTrack.h"
#include "Tracks/MovieSceneSpawnTrack.h"
#include "UObject/StructOnScope.h"
#include "WidgetBlueprint.h"

FClaireonSequenceScript::FClaireonSequenceScript(UMovieSceneSequence* InSequence, UMovieSceneSequence* InOriginal)
	: Sequence(InSequence)
	, Original(InOriginal)
	, Scene(InSequence->GetMovieScene())
{
}

void FClaireonSequenceScript::SetWidgets(UWidgetBlueprint* InBlueprint, UWidgetTree* InTree)
{
	WidgetBlueprint = InBlueprint;
	WidgetTree = InTree;
}

UMovieSceneSequence* FClaireonSequenceScript::MakeCopy(const UMovieSceneSequence* Original)
{
	// Only the movie scene, a copy of the whole asset would compile its Blueprint
	UMovieSceneSequence* Copy = NewObject<UMovieSceneSequence>(GetTransientPackage(), Original->GetClass());
	const FObjectProperty* Property = FindFProperty<FObjectProperty>(Original->GetClass(), TEXT("MovieScene"));
	UMovieScene* From = Original->GetMovieScene();
	if (Property && From)
	{
		Property->SetObjectPropertyValue_InContainer(Copy, DuplicateObject<UMovieScene>(From, Copy, From->GetFName()));
	}
	const UWidgetAnimation* Animation = Cast<UWidgetAnimation>(Original);
	if (Animation)
	{
		CastChecked<UWidgetAnimation>(Copy)->AnimationBindings = Animation->AnimationBindings;
	}
	return Copy;
}

UBlueprint* FClaireonSequenceScript::Director() const
{
	if (WidgetBlueprint)
	{
		return WidgetBlueprint;
	}
	UMovieSceneSequence* Asset = Original ? Original : Sequence;
	const FMovieSceneSequenceEditor* Editor = FMovieSceneSequenceEditor::Find(Asset);
	return Editor ? Editor->FindDirectorBlueprint(Asset) : nullptr;
}

TArray<FClaireonSequenceScript::FPlace> FClaireonSequenceScript::All() const
{
	TArray<FPlace> Out;
	const auto AddTrack = [&Out](UMovieSceneTrack* Track, const FGuid& Binding)
	{
		if (!Track)
		{
			return;
		}
		Out.Add({ Binding, Track, nullptr });
		for (UMovieSceneSection* Section : Track->GetAllSections())
		{
			if (Section)
			{
				Out.Add({ Binding, Track, Section });
			}
		}
	};
	for (UMovieSceneTrack* Track : Scene->GetTracks())
	{
		AddTrack(Track, FGuid());
	}
	AddTrack(Scene->GetCameraCutTrack(), FGuid());
	for (const FMovieSceneBinding& Binding : const_cast<const UMovieScene*>(Scene)->GetBindings())
	{
		Out.Add({ Binding.GetObjectGuid(), nullptr, nullptr });
		for (UMovieSceneTrack* Track : Binding.GetTracks())
		{
			AddTrack(Track, Binding.GetObjectGuid());
		}
	}
	return Out;
}

FString FClaireonSequenceScript::FullId(const FPlace& Place) const
{
	if (Place.IsBinding())
	{
		return Place.Binding.ToString(EGuidFormats::DigitsLower);
	}
	// Tracks and sections have no id of their own, but a name that is saved with them
	const UObject* Object = Place.Section ? static_cast<const UObject*>(Place.Section) : Place.Track;
	return FString::Printf(TEXT("%08x"), FCrc::StrCrc32(*Object->GetPathName(Scene)));
}

FString FClaireonSequenceScript::ShortId(const FPlace& Place) const
{
	const FString Full = FullId(Place);
	int32 Length = 4;
	for (const FString& Other : Ids)
	{
		while (Other != Full && Length < Full.Len() && Other.StartsWith(Full.Left(Length)))
		{
			++Length;
		}
	}
	return Full.Left(Length);
}

bool FClaireonSequenceScript::Find(const FString& Text, FPlace& Out, FString& OutError) const
{
	if (Repeated.Contains(Text))
	{
		OutError = FString::Printf(TEXT("ambiguous node reference '#%s', several new bindings have this name"), *Text);
		return false;
	}
	if (const FPlace* Named = Names.Find(Text))
	{
		Out = *Named;
		return true;
	}
	TArray<FPlace> ById;
	TArray<FPlace> ByName;
	const FString Digits = Text.Replace(TEXT("-"), TEXT("")).ToLower();
	for (const FPlace& Place : All())
	{
		if (Digits.Len() >= 4 && FullId(Place).StartsWith(Digits))
		{
			ById.Add(Place);
		}
		if (Place.IsBinding() && BindingName(Place.Binding).Equals(Text, ESearchCase::IgnoreCase))
		{
			ByName.Add(Place);
		}
	}
	const TArray<FPlace>& Found = ById.Num() > 0 ? ById : ByName;
	if (Found.Num() != 1)
	{
		OutError = Found.Num() > 1
			? FString::Printf(TEXT("ambiguous node reference '#%s', write more characters of the id"), *Text)
			: FString::Printf(TEXT("node reference '#%s' not found, level_sequence_get_text shows the ids"), *Text);
		return false;
	}
	Out = Found[0];
	return true;
}

FString FClaireonSequenceScript::BindingName(const FGuid& Binding) const
{
	if (const FMovieScenePossessable* Possessable = Scene->FindPossessable(Binding))
	{
		return Possessable->GetName();
	}
	const FMovieSceneSpawnable* Spawnable = Scene->FindSpawnable(Binding);
	return Spawnable ? Spawnable->GetName() : FString();
}

FString FClaireonSequenceScript::ClassText(const UClass* Class)
{
	if (!Class->IsNative())
	{
		return Class->GetOutermost()->GetName();
	}
	FString Name = Class->GetName();
	Name.RemoveFromStart(TEXT("MovieScene"));
	return Name;
}

FString FClaireonSequenceScript::KindText(const FPlace& Place) const
{
	if (!Place.IsBinding())
	{
		return ClassText(Place.Section ? Place.Section->GetClass() : Place.Track->GetClass());
	}
	const FMovieScenePossessable* Possessable = Scene->FindPossessable(Place.Binding);
	const UObject* Template = TemplateOf(Place.Binding);
	const UClass* Class = Template ? Template->GetClass() : Possessable ? Possessable->GetPossessedObjectClass() : nullptr;
	return (Template || !Possessable ? TEXT("Spawnable") : TEXT("Possessable")) + (Class ? TEXT(":") + ClassText(Class) : FString());
}

FGuid FClaireonSequenceScript::ParentOf(const FGuid& Binding) const
{
	const FMovieScenePossessable* Possessable = Scene->FindPossessable(Binding);
	return Possessable ? Possessable->GetParent() : FGuid();
}

bool FClaireonSequenceScript::IsPlain(const FString& Name)
{
	for (const TCHAR Sign : Name)
	{
		if (!FChar::IsAlnum(Sign) && Sign != TEXT('_') && Sign != TEXT('-'))
		{
			return false;
		}
	}
	return !Name.IsEmpty();
}

void FClaireonSequenceScript::SplitLine(const FString& Line, FString& OutName, FString& OutValue, bool& bOutAdd)
{
	int32 Equals = INDEX_NONE;
	Line.FindChar(TEXT('='), Equals);
	bOutAdd = Equals > 0 && Line[Equals - 1] == TEXT('+');
	OutName = Line.Left(Equals - (bOutAdd ? 1 : 0)).TrimStartAndEnd();
	OutValue = Line.Mid(Equals + 1).TrimStartAndEnd();
}

FString FClaireonSequenceScript::Quote(const FString& Text)
{
	return TEXT("\"") + Text.Replace(TEXT("\\"), TEXT("\\\\")).Replace(TEXT("\""), TEXT("\\\"")).Replace(TEXT("\n"), TEXT("\\n")) + TEXT("\"");
}

FString FClaireonSequenceScript::Unquote(const FString& Text)
{
	if (Text.Len() < 2 || !Text.StartsWith(TEXT("\"")) || !Text.EndsWith(TEXT("\"")))
	{
		return Text;
	}
	FString Out;
	for (int32 Index = 1; Index < Text.Len() - 1; ++Index)
	{
		const bool bEscaped = Text[Index] == TEXT('\\') && Index + 2 < Text.Len();
		Index += bEscaped ? 1 : 0;
		Out.AppendChar(bEscaped && Text[Index] == TEXT('n') ? TEXT('\n') : Text[Index]);
	}
	return Out;
}

bool FClaireonSequenceScript::IsNumber(const FString& Text)
{
	// IsNumeric alone refuses 1.5e-07
	FString Digits = Text;
	FString Power;
	return Digits.IsNumeric() || (Text.Split(TEXT("e"), &Digits, &Power) && Digits.IsNumeric() && Power.IsNumeric());
}

TArray<FString> FClaireonSequenceScript::SplitOutside(const FString& Text, TCHAR Sign)
{
	TArray<FString> Out;
	int32 Start = 0;
	int32 Depth = 0;
	bool bQuoted = false;
	for (int32 Index = 0; Index <= Text.Len(); ++Index)
	{
		if (Index == Text.Len() || (Text[Index] == Sign && !bQuoted && Depth == 0))
		{
			const FString Part = Text.Mid(Start, Index - Start).TrimStartAndEnd();
			if (!Part.IsEmpty())
			{
				Out.Add(Part);
			}
			Start = Index + 1;
			continue;
		}
		if (bQuoted && Text[Index] == TEXT('\\'))
		{
			++Index;
			continue;
		}
		bQuoted = Text[Index] == TEXT('"') ? !bQuoted : bQuoted;
		Depth += bQuoted ? 0 : Text[Index] == TEXT('(') ? 1 : Text[Index] == TEXT(')') ? -1 : 0;
	}
	return Out;
}

// ---------------------------------------------------------------------------
// Frames
// ---------------------------------------------------------------------------

FString FClaireonSequenceScript::FrameText(FFrameNumber Frame) const
{
	const FFrameRate Ticks = Scene->GetTickResolution();
	const FFrameRate Display = Scene->GetDisplayRate();
	const double Value = ConvertFrameTime(FFrameTime(Frame), Ticks, Display).AsDecimal();
	FString Text;
	for (int32 Digits = 0; Digits < 8; ++Digits)
	{
		Text = FString::Printf(TEXT("%.*f"), Digits, Value);
		if (ConvertFrameTime(FFrameTime::FromDecimal(FCString::Atod(*Text)), Display, Ticks).RoundToFrame() == Frame)
		{
			break;
		}
	}
	return Text;
}

bool FClaireonSequenceScript::ParseFrame(const FString& Text, FFrameNumber& Out, FString& OutError) const
{
	FString Number = Text.TrimStartAndEnd();
	const bool bSeconds = Number.RemoveFromEnd(TEXT("s"));
	if (!Number.IsNumeric())
	{
		OutError = FString::Printf(TEXT("'%s' is not a frame, write '30', '30.5' or '1.5s'"), *Text);
		return false;
	}
	const double Value = FCString::Atod(*Number);
	const FFrameRate Ticks = Scene->GetTickResolution();
	Out = bSeconds ? Ticks.AsFrameTime(Value).RoundToFrame() : ConvertFrameTime(FFrameTime::FromDecimal(Value), Scene->GetDisplayRate(), Ticks).RoundToFrame();
	return true;
}

FString FClaireonSequenceScript::RangeText(const TRange<FFrameNumber>& Range) const
{
	const bool bFrom = Range.GetLowerBound().IsClosed();
	const bool bTo = Range.GetUpperBound().IsClosed();
	return !bFrom && !bTo ? TEXT("all") : (bFrom ? FrameText(UE::MovieScene::DiscreteInclusiveLower(Range)) : FString()) + TEXT("..") + (bTo ? FrameText(UE::MovieScene::DiscreteExclusiveUpper(Range)) : FString());
}

bool FClaireonSequenceScript::ParseRange(const FString& Text, TRange<FFrameNumber>& Out, FString& OutError) const
{
	FString From;
	FString To;
	if (Text.Equals(TEXT("all"), ESearchCase::IgnoreCase))
	{
		Out = TRange<FFrameNumber>::All();
		return true;
	}
	if (!Text.Split(TEXT(".."), &From, &To))
	{
		OutError = FString::Printf(TEXT("'%s' is not a range, write '0..150', '30..' or 'all'"), *Text);
		return false;
	}
	FFrameNumber First;
	FFrameNumber Last;
	const bool bFrom = !From.TrimStartAndEnd().IsEmpty();
	const bool bTo = !To.TrimStartAndEnd().IsEmpty();
	if ((bFrom && !ParseFrame(From, First, OutError)) || (bTo && !ParseFrame(To, Last, OutError)))
	{
		return false;
	}
	if (bFrom && bTo && Last <= First)
	{
		OutError = FString::Printf(TEXT("the range '%s' is empty"), *Text);
		return false;
	}
	Out = TRange<FFrameNumber>(bFrom ? TRangeBound<FFrameNumber>::Inclusive(First) : TRangeBound<FFrameNumber>::Open(), bTo ? TRangeBound<FFrameNumber>::Exclusive(Last) : TRangeBound<FFrameNumber>::Open());
	return true;
}

// ---------------------------------------------------------------------------
// Reading
// ---------------------------------------------------------------------------

FString FClaireonSequenceScript::Write(int32 MaxKeys) const
{
	KeyLimit = MaxKeys;
	Ids.Reset();
	const TArray<FPlace> Places = All();
	for (const FPlace& Place : Places)
	{
		Ids.Add(FullId(Place));
	}
	const FFrameRate Rate = Scene->GetDisplayRate();
	FString Out = FString::Printf(TEXT("DisplayRate = %d%s\nPlayback = %s\n"), Rate.Numerator, Rate.Denominator == 1 ? TEXT("") : *FString::Printf(TEXT("/%d"), Rate.Denominator), *RangeText(Scene->GetPlaybackRange()));
	Out += Scene->GetMarkedFrames().IsEmpty() ? FString() : FString::Printf(TEXT("Marks = %s\n"), *MarksText());
	for (const FPlace& Place : Places)
	{
		const FGuid Parent = Place.IsBinding() ? ParentOf(Place.Binding) : FGuid();
		if (Place.IsBinding() && (!Parent.IsValid() || !Scene->FindBinding(Parent)))
		{
			WriteBinding(Place.Binding, FString(), Out);
		}
	}
	// Behind the bindings, a camera cut names one of them
	for (const FPlace& Place : Places)
	{
		if (Place.IsTrack() && !Place.Binding.IsValid())
		{
			WriteTrack(Place, FString(), Out);
		}
	}
	return Out;
}

void FClaireonSequenceScript::WriteBinding(const FGuid& Binding, const FString& Indent, FString& Out) const
{
	const FPlace Place = { Binding, nullptr, nullptr };
	const FString Deeper = Indent + TEXT("  ");
	const FString Name = BindingName(Binding);
	const bool bPlain = IsPlain(Name);
	Out += FString::Printf(TEXT("%s%s%s #%s\n"), *Indent, *KindText(Place), bPlain ? *(TEXT(" as ") + Name) : TEXT(""), *ShortId(Place));
	if (!bPlain)
	{
		Out += FString::Printf(TEXT("%sName = \"%s\"\n"), *Deeper, *Name);
	}
	const FString Bound = BoundText(Binding);
	if (!Bound.IsEmpty() && Bound != Name)
	{
		Out += FString::Printf(TEXT("%s%s = %s\n"), *Deeper, WidgetBlueprint ? TEXT("Widget") : ParentOf(Binding).IsValid() ? TEXT("Component") : TEXT("Actor"), *Bound);
	}
	const FString Folder = FolderText(Place);
	Out += Folder.IsEmpty() ? FString() : FString::Printf(TEXT("%sFolder = %s\n"), *Deeper, *Folder);
	if (const UObject* Template = TemplateOf(Binding))
	{
		Out += FClaireonPropertyText::Write(Template, Deeper + TEXT("Template."), { TEXT("ActorLabel") });
	}
	for (UMovieSceneTrack* Track : Scene->FindBinding(Binding)->GetTracks())
	{
		if (Track)
		{
			WriteTrack({ Binding, Track, nullptr }, Deeper, Out);
		}
	}
	for (const FMovieSceneBinding& Child : const_cast<const UMovieScene*>(Scene)->GetBindings())
	{
		if (ParentOf(Child.GetObjectGuid()) == Binding)
		{
			WriteBinding(Child.GetObjectGuid(), Deeper, Out);
		}
	}
}

FString FClaireonSequenceScript::FolderText(const FPlace& Place) const
{
	for (UMovieSceneFolder* Root : Scene->GetRootFolders())
	{
		UMovieSceneFolder* Folder = !Root ? nullptr : Place.IsBinding() ? Root->FindFolderContaining(Place.Binding) : Root->FindFolderContaining(Place.Track);
		if (Folder)
		{
			TArray<FName> Path;
			UMovieSceneFolder::CalculateFolderPath(Folder, Scene->GetRootFolders(), Path);
			return FString::JoinBy(Path, TEXT("/"), [](const FName& Each) { return Each.ToString(); });
		}
	}
	return FString();
}

bool FClaireonSequenceScript::SetFolder(const FPlace& Place, const FString& Path, FString& OutError)
{
	if (Path == FolderText(Place))
	{
		return true;
	}
	if (Place.IsBinding() ? ParentOf(Place.Binding).IsValid() : Place.Binding.IsValid())
	{
		OutError = TEXT("value Folder is for a binding or a track that is not under another one");
		return false;
	}
	for (UMovieSceneFolder* Root : Scene->GetRootFolders())
	{
		UMovieSceneFolder* Old = !Root ? nullptr : Place.IsBinding() ? Root->FindFolderContaining(Place.Binding) : Root->FindFolderContaining(Place.Track);
		if (Old)
		{
			Old->Modify();
			if (Place.IsBinding())
			{
				Old->RemoveChildObjectBinding(Place.Binding);
			}
			else
			{
				Old->RemoveChildTrack(Place.Track);
			}
			break;
		}
	}
	TArray<FString> Parts;
	Path.ParseIntoArray(Parts, TEXT("/"));
	UMovieSceneFolder* Folder = nullptr;
	for (const FString& Part : Path == TEXT("None") ? TArray<FString>() : Parts)
	{
		const TArrayView<UMovieSceneFolder* const> Known = Folder ? Folder->GetChildFolders() : Scene->GetRootFolders();
		UMovieSceneFolder* const* Found = Known.FindByPredicate([&Part](const UMovieSceneFolder* Each) { return Each && Each->GetFolderName() == *Part; });
		UMovieSceneFolder* Next = Found ? *Found : NewObject<UMovieSceneFolder>(Scene, NAME_None, RF_Transactional);
		if (!Found)
		{
			Next->SetFolderName(*Part);
			if (Folder)
			{
				Folder->Modify();
				Folder->AddChildFolder(Next);
			}
			else
			{
				Scene->AddRootFolder(Next);
			}
		}
		Folder = Next;
	}
	if (Folder)
	{
		Folder->Modify();
		if (Place.IsBinding())
		{
			Folder->AddChildObjectBinding(Place.Binding);
		}
		else
		{
			Folder->AddChildTrack(Place.Track);
		}
	}
	return true;
}

FString FClaireonSequenceScript::MarksText() const
{
	return FString::JoinBy(Scene->GetMarkedFrames(), TEXT(" | "), [this](const FMovieSceneMarkedFrame& Mark)
	{
		return FrameText(Mark.FrameNumber) + (Mark.Label.IsEmpty() ? FString() : TEXT(": ") + Quote(Mark.Label)) + (Mark.bIsDeterminismFence ? TEXT(" fence") : TEXT(""));
	});
}

bool FClaireonSequenceScript::SetMarks(const FString& Text, FString& OutError)
{
	if (Text == MarksText())
	{
		return true;
	}
	// A mark that stays at its frame keeps the color and the comment
	const TArray<FMovieSceneMarkedFrame> Old = Scene->GetMarkedFrames();
	TArray<FMovieSceneMarkedFrame> Marks;
	for (FString Part : SplitOutside(Text == TEXT("None") ? FString() : Text, TEXT('|')))
	{
		const bool bFence = Part.RemoveFromEnd(TEXT(" fence"));
		FString Frame = Part;
		FString Label;
		Part.Split(TEXT(":"), &Frame, &Label);
		FFrameNumber Number;
		if (!ParseFrame(Frame, Number, OutError))
		{
			OutError += TEXT(". Marks are '30: \"Door\" | 60'");
			return false;
		}
		const FMovieSceneMarkedFrame* Same = Old.FindByPredicate([Number](const FMovieSceneMarkedFrame& Each) { return Each.FrameNumber == Number; });
		FMovieSceneMarkedFrame& Mark = Marks.Add_GetRef(Same ? *Same : FMovieSceneMarkedFrame(Number));
		Mark.Label = Unquote(Label.TrimStartAndEnd());
		Mark.bIsDeterminismFence = bFence;
	}
	Scene->DeleteMarkedFrames();
	for (const FMovieSceneMarkedFrame& Mark : Marks)
	{
		Scene->AddMarkedFrame(Mark);
	}
	Scene->SortMarkedFrames();
	return true;
}

FString FClaireonSequenceScript::BoundText(const FGuid& Binding) const
{
	if (const UWidgetAnimation* Animation = Cast<UWidgetAnimation>(Sequence))
	{
		const FWidgetAnimationBinding* Widget = Animation->AnimationBindings.FindByPredicate([&Binding](const FWidgetAnimationBinding& Each) { return Each.AnimationGuid == Binding; });
		return !Widget ? FString() : Widget->bIsRootWidget ? TEXT("self") : Widget->WidgetName.ToString() + (Widget->SlotWidgetName.IsNone() ? TEXT("") : TEXT(".Slot"));
	}
	const UMovieSceneSequence* Asset = Original ? Original : Sequence;
	const FMovieSceneBindingReferences* References = Asset->GetBindingReferences();
	TArray<FString> Out;
	for (const FMovieSceneBindingReference& Reference : References ? References->GetReferences(Binding) : TArrayView<const FMovieSceneBindingReference>())
	{
		// (uobj://actor?payload0=/Path/Level.Level:PersistentLevel.Actor)
		FString Text;
		FString Path;
		FMovieSceneBindingReference::StaticStruct()->FindPropertyByName(TEXT("Locator"))->ExportTextItem_InContainer(Text, &Reference, nullptr, nullptr, PPF_None);
		if (!Text.Split(TEXT("payload0="), nullptr, &Path))
		{
			continue;
		}
		Path.RemoveFromEnd(TEXT(")"));
		// Some engine versions write the signs of the path as codes
		Path = FGenericPlatformHttp::UrlDecode(Path);
		FString Level;
		FString Name;
		if (Path.Split(TEXT(":"), &Level, &Name))
		{
			Path = FPackageName::GetShortName(FPackageName::ObjectPathToPackageName(Level)) + TEXT(":") + Name.RightChop(Name.Find(TEXT(".")) + 1);
		}
		Out.Add(Path);
	}
	return FString::Join(Out, TEXT(", "));
}

UObject* FClaireonSequenceScript::TemplateOf(const FGuid& Binding) const
{
	if (FMovieSceneSpawnable* Spawnable = Scene->FindSpawnable(Binding))
	{
		return Spawnable->GetObjectTemplate();
	}
	// The other kind of spawnable, a possessable that makes its object
	const UMovieSceneSequence* Asset = Original ? Original : Sequence;
	const FMovieSceneBindingReferences* References = Asset->GetBindingReferences();
	UMovieSceneCustomBinding* Custom = References ? const_cast<UMovieSceneCustomBinding*>(References->GetCustomBinding(Binding, 0)) : nullptr;
	UMovieSceneSpawnableBindingBase* Spawner = Cast<UMovieSceneSpawnableBindingBase>(Custom);
	return Spawner ? Spawner->GetObjectTemplate() : nullptr;
}

void FClaireonSequenceScript::WriteTrack(const FPlace& Place, const FString& Indent, FString& Out) const
{
	const FString Deeper = Indent + TEXT("  ");
	UMovieSceneTrack* Track = Place.Track;
	Out += FString::Printf(TEXT("%s%s #%s\n"), *Indent, *KindText(Place), *ShortId(Place));
	const UMovieScenePropertyTrack* PropertyTrack = Cast<UMovieScenePropertyTrack>(Track);
	const FName Path = PropertyTrack ? PropertyTrack->GetPropertyPath() : NAME_None;
	if (PropertyTrack && Path != GetDefault<UMovieScenePropertyTrack>(Track->GetClass())->GetPropertyPath())
	{
		Out += FString::Printf(TEXT("%sProperty = %s\n"), *Deeper, *Path.ToString());
	}
	const UMovieSceneNameableTrack* Nameable = Cast<UMovieSceneNameableTrack>(Track);
	const FString Shown = Nameable ? Nameable->GetDisplayName().ToString() : FString();
	if (Nameable && Shown != Nameable->GetDefaultDisplayName().ToString() && (!PropertyTrack || (Shown != PropertyTrack->GetPropertyName().ToString() && Shown != FName::NameToDisplayString(PropertyTrack->GetPropertyName().ToString(), false))))
	{
		Out += FString::Printf(TEXT("%sDisplayName = \"%s\"\n"), *Deeper, *Shown);
	}
	const FString Folder = FolderText(Place);
	Out += Folder.IsEmpty() ? FString() : FString::Printf(TEXT("%sFolder = %s\n"), *Deeper, *Folder);
	if (Track->IsEvalDisabled(false))
	{
		Out += Deeper + TEXT("Disabled = True\n");
	}
	Out += FClaireonPropertyText::Write(Track, Deeper, { TEXT("TrackTint"), TEXT("DisplayOptions"), TEXT("DisplayName"), TEXT("TrackRowDisplayNames") });
	for (UMovieSceneSection* Section : Track->GetAllSections())
	{
		if (Section)
		{
			WriteSection({ Place.Binding, Track, Section }, Deeper, Out);
		}
	}
}

void FClaireonSequenceScript::WriteSection(const FPlace& Place, const FString& Indent, FString& Out) const
{
	const FString Deeper = Indent + TEXT("  ");
	UMovieSceneSection* Section = Place.Section;
	Out += FString::Printf(TEXT("%s%s #%s\n"), *Indent, *KindText(Place), *ShortId(Place));

	// The values a new section of the same track starts with
	UMovieSceneTrack* NewTrack = NewObject<UMovieSceneTrack>(NewObject<UMovieScene>(GetTransientPackage()), Place.Track->GetClass());
	const FIntProperty* Size = FindFProperty<FIntProperty>(NewTrack->GetClass(), TEXT("NumChannelsUsed"));
	const int32 ChannelCount = Size ? Size->GetPropertyValue_InContainer(Place.Track) : 0;
	if (Size)
	{
		Size->SetPropertyValue_InContainer(NewTrack, ChannelCount);
	}
	// A vector track without a size stops the editor when it makes a section
	UMovieSceneSection* Fresh = Size && ChannelCount < 2 ? nullptr : NewTrack->CreateNewSection();
	if (!Fresh || Fresh->GetClass() != Section->GetClass())
	{
		Fresh = NewObject<UMovieSceneSection>(NewTrack, Section->GetClass());
	}

	const TRange<FFrameNumber> Range = Section->GetRange();
	if (!Section->GetSupportsInfiniteRange() || Range.GetLowerBound().IsClosed() || Range.GetUpperBound().IsClosed())
	{
		Out += FString::Printf(TEXT("%sRange = %s\n"), *Deeper, *RangeText(Range));
	}
	if (Section->GetRowIndex() != 0)
	{
		Out += FString::Printf(TEXT("%sRow = %d\n"), *Deeper, Section->GetRowIndex());
	}
	const FOptionalMovieSceneBlendType Blend = Section->GetBlendType();
	const FOptionalMovieSceneBlendType FreshBlend = Fresh->GetBlendType();
	if (Blend.IsValid() && (!FreshBlend.IsValid() || Blend.Get() != FreshBlend.Get()))
	{
		Out += FString::Printf(TEXT("%sBlend = %s\n"), *Deeper, *StaticEnum<EMovieSceneBlendType>()->GetNameStringByValue(static_cast<int64>(Blend.Get())));
	}

	for (const bool bIn : { true, false })
	{
		if (bIn ? Section->Easing.bManualEaseIn : Section->Easing.bManualEaseOut)
		{
			Out += FString::Printf(TEXT("%s%s = %s\n"), *Deeper, bIn ? TEXT("EaseIn") : TEXT("EaseOut"), *FrameText(bIn ? Section->Easing.ManualEaseInDuration : Section->Easing.ManualEaseOutDuration));
		}
	}

	TSet<FName> Skip = { TEXT("SectionRange"), TEXT("TimecodeSource"), TEXT("ColorTint"), TEXT("Easing") };
	for (TFieldIterator<FStructProperty> It(Section->GetClass()); It; ++It)
	{
		void* Value = It->ContainerPtrToValuePtr<void>(Section);
		const bool bEvent = It->Struct == FMovieSceneEvent::StaticStruct();
		if (bEvent || It->Struct == FMovieSceneObjectBindingID::StaticStruct())
		{
			Skip.Add(It->GetFName());
			const FString Text = bEvent ? EventText(*static_cast<FMovieSceneEvent*>(Value), Section) : ValueText(*It, Value, FChannel(), Section);
			Out += Text == TEXT("None") ? FString() : FString::Printf(TEXT("%s%s = %s\n"), *Deeper, *It->GetName(), *Text);
		}
	}
	Out += FClaireonPropertyText::Write(Section, Deeper, Skip);

	const TArray<FChannel> FreshChannels = Channels(Fresh);
	TArray<FString> Long;
	for (const FChannel& Channel : Channels(Section))
	{
		const FArrayProperty* Times = KeyArray(Channel.Struct, TEXT("KeyTimes"));
		if (KeyLimit > 0 && Times && FScriptArrayHelper(Times, Times->ContainerPtrToValuePtr<void>(Channel.Data)).Num() > KeyLimit)
		{
			Long.Add(Channel.Name);
			continue;
		}
		const FChannel* Same = FreshChannels.FindByPredicate([&Channel](const FChannel& Other) { return Other.Name == Channel.Name && Other.Struct == Channel.Struct; });
		const FString Default = DefaultText(Channel, Section);
		if (Default != (Same ? DefaultText(*Same, Fresh) : FString()))
		{
			Out += FString::Printf(TEXT("%s%s = %s\n"), *Deeper, Channel.Name.IsEmpty() ? TEXT("Default") : *Channel.Name, Default.IsEmpty() ? TEXT("None") : *Default);
		}
		const FString Suffix = Channel.Name.IsEmpty() ? FString() : TEXT(".") + Channel.Name;
		const FString Keys = KeysText(Channel, Section);
		if (!Keys.IsEmpty())
		{
			Out += FString::Printf(TEXT("%sKeys%s = %s\n"), *Deeper, *Suffix, *Keys);
		}
		const FString Infinity = InfinityText(Channel);
		if (!Infinity.IsEmpty() && Infinity != TEXT("Constant, Constant"))
		{
			Out += FString::Printf(TEXT("%sInfinity%s = %s\n"), *Deeper, *Suffix, *Infinity);
		}
	}
	if (!Long.IsEmpty())
	{
		const int32 Shown = FMath::Min(3, Long.Num());
		Out += FString::Printf(TEXT("%s# %d channel(s) with more than %d keys, max_keys=0 shows them: %s%s\n"), *Deeper, Long.Num(), KeyLimit, *FString::Join(MakeArrayView(Long.GetData(), Shown), TEXT(", ")), Shown < Long.Num() ? TEXT(", ...") : TEXT(""));
	}
}

TArray<FClaireonSequenceScript::FChannel> FClaireonSequenceScript::Channels(UMovieSceneSection* Section)
{
	TArray<FChannel> Out;
	const UMovieSceneComponentMaterialParameterSection* Material = Cast<UMovieSceneComponentMaterialParameterSection>(Section);
	for (const FMovieSceneChannelEntry& Entry : Section->GetChannelProxy().GetAllEntries())
	{
		UScriptStruct* Struct = FindFirstObjectSafe<UScriptStruct>(*Entry.GetChannelTypeName().ToString());
		const TArrayView<const FMovieSceneChannelMetaData> Meta = Entry.GetMetaData();
		for (int32 Index = 0; Struct && Index < Entry.GetChannels().Num(); ++Index)
		{
			if (!Meta.IsValidIndex(Index) || Meta[Index].bEnabled)
			{
				FString Name = Meta.IsValidIndex(Index) && !Meta[Index].Name.IsNone() ? Meta[Index].Name.ToString() : FString();
				// Inputs of a sound have the C++ type behind the name, 'Loopstruct FMovieSceneBoolChannel'
				const int32 Type = Name.Find(TEXT("FMovieScene"), ESearchCase::CaseSensitive);
				if (Type > 0)
				{
					Name.LeftInline(Type);
					Name.RemoveFromEnd(TEXT("struct "));
				}
				// The engine calls the red of 'Tint' 'TintR', behind all the numbers
				if (Material && Index >= Material->ScalarParameterInfosAndCurves.Num())
				{
					Name.InsertAt(Name.Len() - 1, TEXT("."));
				}
				Out.Add({ Entry.GetChannels()[Index], Struct, Name });
			}
		}
	}
	return Out;
}

const FArrayProperty* FClaireonSequenceScript::KeyArray(const UScriptStruct* Struct, const TCHAR* Meta)
{
	for (TFieldIterator<FArrayProperty> It(Struct); It; ++It)
	{
		if (It->HasMetaData(Meta))
		{
			return *It;
		}
	}
	return nullptr;
}

FString FClaireonSequenceScript::KeysText(const FChannel& Channel, UMovieSceneSection* Section) const
{
	const FArrayProperty* TimesProperty = KeyArray(Channel.Struct, TEXT("KeyTimes"));
	const FArrayProperty* ValuesProperty = KeyArray(Channel.Struct, TEXT("KeyValues"));
	if (!TimesProperty || !ValuesProperty)
	{
		return FString();
	}
	FScriptArrayHelper Times(TimesProperty, TimesProperty->ContainerPtrToValuePtr<void>(Channel.Data));
	FScriptArrayHelper Values(ValuesProperty, ValuesProperty->ContainerPtrToValuePtr<void>(Channel.Data));
	TArray<FString> Frames;
	TArray<FString> Texts;
	for (int32 Index = 0; Index < FMath::Min(Times.Num(), Values.Num()); ++Index)
	{
		Frames.Add(FrameText(*reinterpret_cast<const FFrameNumber*>(Times.GetRawPtr(Index))));
		Texts.Add(ValueText(ValuesProperty->Inner, Values.GetRawPtr(Index), Channel, Section));
	}
	FString Out;
	for (int32 Index = 0; Index < Frames.Num(); ++Index)
	{
		// The same value on every frame, as in baked animation, is one key '0..20: 5'
		int32 Last = Index;
		while (Last + 1 < Frames.Num() && Texts[Last + 1] == Texts[Index] && !Frames[Last].Contains(TEXT(".")) && Frames[Last + 1] == FString::FromInt(FCString::Atoi(*Frames[Last]) + 1))
		{
			++Last;
		}
		Last = Last - Index > 1 ? Last : Index;
		Out += FString::Printf(TEXT("%s%s%s: %s"), Index > 0 ? TEXT(" | ") : TEXT(""), *Frames[Index], Last > Index ? *(TEXT("..") + Frames[Last]) : TEXT(""), *Texts[Index]);
		Index = Last;
	}
	return Out;
}

FString FClaireonSequenceScript::DefaultText(const FChannel& Channel, UMovieSceneSection* Section) const
{
	const FProperty* Default = Channel.Struct->FindPropertyByName(TEXT("DefaultValue"));
	const FBoolProperty* Has = FindFProperty<FBoolProperty>(Channel.Struct, TEXT("bHasDefaultValue"));
	if (!Default || (Has && !Has->GetPropertyValue_InContainer(Channel.Data)))
	{
		return FString();
	}
	const FString Text = ValueText(Default, Default->ContainerPtrToValuePtr<void>(Channel.Data), Channel, Section);
	return !Has && Text == TEXT("None") ? FString() : Text;
}

FString FClaireonSequenceScript::InfinityText(const FChannel& Channel)
{
	const FByteProperty* Before = FindFProperty<FByteProperty>(Channel.Struct, TEXT("PreInfinityExtrap"));
	const FByteProperty* After = FindFProperty<FByteProperty>(Channel.Struct, TEXT("PostInfinityExtrap"));
	if (!Before || !After || !Before->Enum)
	{
		return FString();
	}
	const auto Text = [&Channel](const FByteProperty* Property)
	{
		return Property->Enum->GetNameStringByValue(Property->GetPropertyValue_InContainer(Channel.Data)).Replace(TEXT("RCCE_"), TEXT(""));
	};
	return Text(Before) + TEXT(", ") + Text(After);
}

/** Interpolation behind the value, tangents are per second */
template <typename ValueType>
static FString CurveText(const ValueType& Key, int32 Digits, double TicksPerSecond)
{
	FString Out = Key.Value == 0 ? TEXT("0") : FString::Printf(TEXT("%.*g"), Digits, static_cast<double>(Key.Value));
	const FMovieSceneTangentData& Tangent = Key.Tangent;
	if (Key.InterpMode != RCIM_Cubic)
	{
		return Out + (Key.InterpMode == RCIM_Linear ? TEXT(" linear") : Key.InterpMode == RCIM_Constant ? TEXT(" constant") : TEXT(" none"));
	}
	if (Key.TangentMode == RCTM_Auto)
	{
		Out += TEXT(" auto");
	}
	else if (Key.TangentMode == RCTM_User)
	{
		Out += FString::Printf(TEXT(" user %.7g"), Tangent.LeaveTangent * TicksPerSecond);
	}
	else if (Key.TangentMode == RCTM_Break)
	{
		Out += FString::Printf(TEXT(" break %.7g %.7g"), Tangent.ArriveTangent * TicksPerSecond, Tangent.LeaveTangent * TicksPerSecond);
	}
	if (Tangent.TangentWeightMode != RCTWM_WeightedNone)
	{
		Out += FString::Printf(TEXT(" weight %s %.7g %.7g"), Tangent.TangentWeightMode == RCTWM_WeightedArrive ? TEXT("arrive") : Tangent.TangentWeightMode == RCTWM_WeightedLeave ? TEXT("leave") : TEXT("both"), Tangent.ArriveTangentWeight, Tangent.LeaveTangentWeight);
	}
	return Out;
}

template <typename ValueType>
static bool ParseCurve(const FString& Text, ValueType& Out, double TicksPerSecond, FString& OutError)
{
	TArray<FString> Words;
	Text.ParseIntoArrayWS(Words);
	if (Words.IsEmpty() || !FClaireonSequenceScript::IsNumber(Words[0]))
	{
		OutError = FString::Printf(TEXT("value '%s' is not a number"), *Text);
		return false;
	}
	Out = ValueType(FCString::Atod(*Words[0]));
	Out.InterpMode = RCIM_Cubic;
	Out.TangentMode = RCTM_SmartAuto;
	const auto Number = [&Words](int32 Index) { return Words.IsValidIndex(Index) ? FCString::Atod(*Words[Index]) : 0.0; };
	for (int32 Word = 1; Word < Words.Num(); ++Word)
	{
		const FString Mode = Words[Word].ToLower();
		if (Mode == TEXT("linear") || Mode == TEXT("constant") || Mode == TEXT("none"))
		{
			Out.InterpMode = Mode == TEXT("linear") ? RCIM_Linear : Mode == TEXT("constant") ? RCIM_Constant : RCIM_None;
			Out.TangentMode = RCTM_Auto;
		}
		else if (Mode == TEXT("auto"))
		{
			Out.TangentMode = RCTM_Auto;
		}
		else if (Mode == TEXT("user"))
		{
			Out.TangentMode = RCTM_User;
			Out.Tangent.ArriveTangent = Out.Tangent.LeaveTangent = Number(++Word) / TicksPerSecond;
		}
		else if (Mode == TEXT("break"))
		{
			Out.TangentMode = RCTM_Break;
			Out.Tangent.ArriveTangent = Number(++Word) / TicksPerSecond;
			Out.Tangent.LeaveTangent = Number(++Word) / TicksPerSecond;
		}
		else if (Mode == TEXT("weight"))
		{
			const FString Side = Words.IsValidIndex(Word + 1) ? Words[Word + 1].ToLower() : FString();
			Out.Tangent.TangentWeightMode = Side == TEXT("arrive") ? RCTWM_WeightedArrive : Side == TEXT("leave") ? RCTWM_WeightedLeave : RCTWM_WeightedBoth;
			Out.Tangent.ArriveTangentWeight = Number(Word + 2);
			Out.Tangent.LeaveTangentWeight = Number(Word + 3);
			Word += 3;
		}
		else
		{
			OutError = FString::Printf(TEXT("value '%s': '%s' is not one of linear, constant, auto, user <slope>, break <in> <out>"), *Text, *Words[Word]);
			return false;
		}
	}
	return true;
}

FString FClaireonSequenceScript::ValueText(const FProperty* Property, const void* Value, const FChannel& Channel, UMovieSceneSection* Section) const
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	const UScriptStruct* Struct = StructProperty ? StructProperty->Struct.Get() : nullptr;
	const double TicksPerSecond = Scene->GetTickResolution().AsDecimal();
	if (Struct == FMovieSceneFloatValue::StaticStruct())
	{
		return CurveText(*static_cast<const FMovieSceneFloatValue*>(Value), 7, TicksPerSecond);
	}
	if (Struct == FMovieSceneDoubleValue::StaticStruct())
	{
		return CurveText(*static_cast<const FMovieSceneDoubleValue*>(Value), 10, TicksPerSecond);
	}
	if (Struct == FMovieSceneEvent::StaticStruct())
	{
		return EventText(*static_cast<FMovieSceneEvent*>(const_cast<void*>(Value)), Section);
	}
	if (Struct == FMovieSceneObjectPathChannelKeyValue::StaticStruct())
	{
		const FSoftObjectPath Path = static_cast<const FMovieSceneObjectPathChannelKeyValue*>(Value)->GetSoftPtr().ToSoftObjectPath();
		return Path.IsNull() ? TEXT("None") : Path.ToString();
	}
	const FMovieSceneActorReferenceKey* Reference = Struct == FMovieSceneActorReferenceKey::StaticStruct() ? static_cast<const FMovieSceneActorReferenceKey*>(Value) : nullptr;
	const FMovieSceneObjectBindingID* Binding = Reference ? &Reference->Object : Struct == FMovieSceneObjectBindingID::StaticStruct() ? static_cast<const FMovieSceneObjectBindingID*>(Value) : nullptr;
	if (Binding && (!Reference || (Reference->ComponentName.IsNone() && Reference->SocketName.IsNone())))
	{
		if (!Binding->GetGuid().IsValid())
		{
			return TEXT("None");
		}
		if (Scene->FindBinding(Binding->GetGuid()) && *Binding == FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Binding->GetGuid())))
		{
			return TEXT("#") + ShortId({ Binding->GetGuid(), nullptr, nullptr });
		}
	}
	const FObjectProperty* EnumOf = Property->IsA<FByteProperty>() && Channel.Struct ? FindFProperty<FObjectProperty>(Channel.Struct, TEXT("Enum")) : nullptr;
	if (const UEnum* Enum = EnumOf ? Cast<UEnum>(EnumOf->GetObjectPropertyValue_InContainer(Channel.Data)) : nullptr)
	{
		return Enum->GetNameStringByValue(*static_cast<const uint8*>(Value));
	}
	if (Property->IsA<FFloatProperty>() || Property->IsA<FDoubleProperty>())
	{
		const double Number = CastField<FNumericProperty>(Property)->GetFloatingPointPropertyValue(Value);
		return Number == 0.0 ? TEXT("0") : FString::Printf(TEXT("%.*g"), Property->IsA<FFloatProperty>() ? 7 : 10, Number);
	}
	FString Text;
	Property->ExportTextItem_Direct(Text, Value, nullptr, Section, PPF_None);
	return Property->IsA<FStrProperty>() ? Quote(Text) : Text;
}

FString FClaireonSequenceScript::EventText(FMovieSceneEvent& Event, UMovieSceneSection* Section) const
{
	UBlueprint* Blueprint = Director();
	const UK2Node* Node = Blueprint ? FMovieSceneEventUtils::FindEndpoint(&Event, Cast<UMovieSceneEventSectionBase>(Section), Blueprint) : nullptr;
	if (!Node)
	{
		return TEXT("None");
	}
	const UK2Node_CustomEvent* Custom = Cast<UK2Node_CustomEvent>(Node);
	const FString Name = Custom ? Custom->CustomFunctionName.ToString() : Node->GetGraph()->GetName();
	TArray<FString> Payload;
	for (const TPair<FName, FMovieSceneEventPayloadVariable>& Pair : Event.PayloadVariables)
	{
		const FString Value = Pair.Value.ObjectValue.IsNull() ? Pair.Value.Value : Pair.Value.ObjectValue.ToString();
		const bool bQuote = Value.IsEmpty() || Value.FindLastCharByPredicate([](TCHAR Sign) { return FCString::Strchr(TEXT(" \t\n,|()\"\\"), Sign) != nullptr; }) != INDEX_NONE;
		Payload.Add(FString::Printf(TEXT("%s=%s"), *Pair.Key.ToString(), bQuote ? *Quote(Value) : *Value));
	}
	return (IsPlain(Name) ? Name : TEXT("\"") + Name + TEXT("\"")) + (Payload.IsEmpty() ? FString() : TEXT("(") + FString::Join(Payload, TEXT(", ")) + TEXT(")"));
}

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

bool FClaireonSequenceScript::Run(const FString& Script, FString& OutError)
{
	Sequence->Modify();
	Scene->Modify();
	for (const FPlace& Place : All())
	{
		if (Place.Track)
		{
			(Place.Section ? static_cast<UObject*>(Place.Section) : Place.Track)->Modify();
		}
	}
	const FPlace Root;
	bFromOther = FClaireonTreeText::IsFromOther(Script, [this](const FString& Id)
		{
			FPlace Place;
			FString Error;
			return Find(Id, Place, Error);
		});
	return FClaireonTreeText::Run<FPlace>(Script,
		[this](const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& Error)
		{
			return RunNodeLine(Line, Above, Out, Error);
		},
		[this](const FPlace& Place, const FString& Line, FString& Error)
		{
			return RunValue(Place, Line, Error);
		},
		[this](const FString& Id, FString& Error)
		{
			return Remove(Id, Error);
		}, OutError, &Root) && Complete(OutError);
}

bool FClaireonSequenceScript::RunNodeLine(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& OutError)
{
	if (Line.Index != INDEX_NONE)
	{
		OutError = TEXT("'at' has no meaning in a sequence, a section takes 'Row = 1'");
		return false;
	}
	const bool bNew = bFromOther && !Line.Class.IsEmpty() && !Names.Contains(Line.Id);
	if (!Line.Id.IsEmpty() && !bNew)
	{
		if (!Find(Line.Id, Out, OutError))
		{
			return false;
		}
		const FString Kind = KindText(Out);
		FString Short = Kind;
		Short.Split(TEXT(":"), &Short, nullptr);
		if (!Line.Class.IsEmpty() && !Line.Class.Equals(Kind, ESearchCase::IgnoreCase) && !Line.Class.Equals(Out.Section ? TEXT("Section") : *Short, ESearchCase::IgnoreCase))
		{
			OutError = FString::Printf(TEXT("'#%s' is a '%s', not a '%s'"), *Line.Id, *Kind, *Line.Class);
			return false;
		}
		const bool bUnder = !Above || (Out.Section ? Above->Track == Out.Track && !Above->Section : Out.Track ? Above->IsBinding() && Above->Binding == Out.Binding : Above->IsBinding() && ParentOf(Out.Binding) == Above->Binding);
		if (!bUnder)
		{
			OutError = FString::Printf(TEXT("'#%s' is not under the node above and parts of a sequence do not move, make a new one and 'del #%s'"), *Line.Id, *Line.Id);
			return false;
		}
		if (Out.IsBinding() && !Line.Name.IsEmpty() && Line.Name != BindingName(Out.Binding))
		{
			Scene->SetObjectDisplayName(Out.Binding, FText::FromString(Line.Name));
			++ValuesSet;
		}
		return true;
	}
	const bool bBinding = Line.Class.StartsWith(TEXT("Possessable")) || Line.Class.StartsWith(TEXT("Spawnable"));
	const bool bOk = bBinding ? MakeBinding(Line, Above, Out, OutError)
		: Line.Class.EndsWith(TEXT("Section")) ? MakeSection(Line.Class, Above ? *Above : FPlace(), Out, OutError)
		: MakeTrack(Line.Class, Above, Out, OutError);
	if (!bOk)
	{
		return false;
	}
	New.Add(Out);
	if (!Line.Name.IsEmpty())
	{
		// Components of two actors often have the same name
		if (Names.Contains(Line.Name))
		{
			Repeated.Add(Line.Name);
		}
		Names.Add(Line.Name, Out);
	}
	if (bNew)
	{
		Names.Add(Line.Id, Out);
	}
	return true;
}

bool FClaireonSequenceScript::MakeBinding(const FClaireonTreeText::FNodeLine& Line, const FPlace* Above, FPlace& Out, FString& OutError)
{
	if (Above && !Above->IsBinding())
	{
		OutError = TEXT("a binding goes under another binding, or not indented");
		return false;
	}
	const bool bSpawnable = Line.Class.StartsWith(TEXT("Spawnable"));
	FString Type;
	Line.Class.Split(TEXT(":"), nullptr, &Type);
	UClass* Class = nullptr;
	if (!Type.IsEmpty())
	{
		ClaireonNameResolver::FNameResolveResult Found;
		Class = ClaireonNameResolver::ResolveClassName(Type, nullptr, Found);
		if (!Class)
		{
			OutError = FString::Printf(TEXT("class '%s': %s"), *Type, *Found.Error);
			return false;
		}
	}
	const FString Name = !Line.Name.IsEmpty() ? Line.Name : Class ? Class->GetName() : TEXT("Actor");
	if (WidgetBlueprint)
	{
		if (bSpawnable)
		{
			OutError = TEXT("a widget animation has no spawnables, write 'Possessable as WidgetName'");
			return false;
		}
		Out.Binding = Scene->AddPossessable(Name, Class ? Class : UWidget::StaticClass());
		if (Above)
		{
			Scene->FindPossessable(Out.Binding)->SetParent(Above->Binding, Scene);
		}
		// Another name needs a line 'Widget = Name' below
		FString Later;
		BindWidget(Out.Binding, Name, Later);
		return true;
	}
	if (bSpawnable)
	{
		if (!Class || Class->HasAnyClassFlags(CLASS_Abstract) || Above)
		{
			OutError = Above ? TEXT("a spawnable is not indented under another binding") : TEXT("a spawnable needs a class that can be made, like 'Spawnable:CineCameraActor as Cam'");
			return false;
		}
		UObject* Template = NewObject<UObject>(Scene, Class, MakeUniqueObjectName(Scene, Class, *Name), RF_Transactional);
		Out.Binding = Scene->AddSpawnable(Name, *Template);
		return true;
	}

	// A component is found by its name in the actor above
	UObject* Parent = nullptr;
	UObject* Component = Above ? FindComponent(Above->Binding, Name, Parent) : nullptr;
	if (Above)
	{
		if (!Component && !Class)
		{
			OutError = FString::Printf(TEXT("no component '%s' in the actor above%s, write its class: 'Possessable:PointLightComponent as %s'"), *Name, Parent ? TEXT("") : TEXT(" (the level of the actor is not open)"), *Name);
			return false;
		}
	}
	Out.Binding = Scene->AddPossessable(Name, Component ? Component->GetClass() : Class ? Class : AActor::StaticClass());
	if (Above)
	{
		Scene->FindPossessable(Out.Binding)->SetParent(Above->Binding, Scene);
		if (FMovieSceneSpawnable* Spawnable = Scene->FindSpawnable(Above->Binding))
		{
			Spawnable->AddChildPossessable(Out.Binding);
		}
		if (Component)
		{
			Sequence->BindPossessableObject(Out.Binding, *Component, Parent);
		}
	}
	return true;
}

UObject* FClaireonSequenceScript::FindComponent(const FGuid& Actor, const FString& Name, UObject*& OutActor) const
{
	OutActor = TemplateOf(Actor);
	if (!OutActor)
	{
		TArray<UObject*, TInlineAllocator<1>> Bound;
		const UE::UniversalObjectLocator::FResolveParams Level(GEditor->GetEditorWorldContext().World());
		Sequence->LocateBoundObjects(Actor, Level, Bound);
		if (Bound.IsEmpty() && Original)
		{
			// The copy knows only what the script has bound
			Original->LocateBoundObjects(Actor, Level, Bound);
		}
		OutActor = Bound.IsEmpty() ? nullptr : Bound[0];
	}
	return OutActor ? StaticFindObjectFast(UActorComponent::StaticClass(), OutActor, *Name) : nullptr;
}

bool FClaireonSequenceScript::MakeTrack(const FString& Class, const FPlace* Above, FPlace& Out, FString& OutError)
{
	if (Above && !Above->IsBinding())
	{
		OutError = FString::Printf(TEXT("'%s' is a track, it goes under a binding, or not indented for a track of the whole sequence. A part of a track is a 'Section'"), *Class);
		return false;
	}
	UClass* TrackClass = FClaireonSequenceHelpers::ResolveTrackClass(Class);
	ClaireonNameResolver::FNameResolveResult Found;
	for (const FString& Name : { TEXT("MovieScene") + Class, Class, TEXT("MovieScene") + Class + TEXT("Track") })
	{
		TrackClass = TrackClass ? TrackClass : ClaireonNameResolver::ResolveClassName(Name, UMovieSceneTrack::StaticClass(), Found);
	}
	if (!TrackClass || TrackClass->HasAnyClassFlags(CLASS_Abstract))
	{
		OutError = FString::Printf(TEXT("class '%s' is not a track, level_sequence_list_track_types shows them. A new binding is 'Possessable as Name'"), *Class);
		return false;
	}
	if (Sequence->IsTrackSupported(TrackClass) == ETrackSupport::NotSupported)
	{
		OutError = FString::Printf(TEXT("class '%s' is not supported by this kind of sequence"), *ClassText(TrackClass));
		return false;
	}
	const bool bCut = TrackClass->IsChildOf<UMovieSceneCameraCutTrack>();
	if (bCut && (Above || Scene->GetCameraCutTrack()))
	{
		OutError = Above ? TEXT("the camera cut track is not indented, it belongs to the whole sequence") : TEXT("the sequence has a camera cut track already, use its id");
		return false;
	}
	Out.Binding = Above ? Above->Binding : FGuid();
	Out.Track = bCut ? Scene->AddCameraCutTrack(TrackClass) : Above ? Scene->AddTrack(TrackClass, Above->Binding) : Scene->AddTrack(TrackClass);
	if (!Out.Track)
	{
		OutError = FString::Printf(TEXT("the sequence did not take a '%s'"), *Class);
	}
	return Out.Track != nullptr;
}

bool FClaireonSequenceScript::MakeSection(const FString& Class, const FPlace& Above, FPlace& Out, FString& OutError)
{
	if (!Above.IsTrack())
	{
		OutError = TEXT("a section has to be indented under its track");
		return false;
	}
	const FIntProperty* Size = FindFProperty<FIntProperty>(Above.Track->GetClass(), TEXT("NumChannelsUsed"));
	if (Size && Size->GetPropertyValue_InContainer(Above.Track) < 2)
	{
		OutError = TEXT("a vector track needs a line 'Property = Name' of a vector property above its first section");
		return false;
	}
	Out = Above;
	Out.Section = Above.Track->CreateNewSection();
	if (!Class.Equals(TEXT("Section"), ESearchCase::IgnoreCase) && (!Out.Section || !ClassText(Out.Section->GetClass()).Equals(Class, ESearchCase::IgnoreCase)))
	{
		ClaireonNameResolver::FNameResolveResult Found;
		UClass* SectionClass = ClaireonNameResolver::ResolveClassName(TEXT("MovieScene") + Class, UMovieSceneSection::StaticClass(), Found);
		SectionClass = SectionClass ? SectionClass : ClaireonNameResolver::ResolveClassName(Class, UMovieSceneSection::StaticClass(), Found);
		if (!SectionClass || SectionClass->HasAnyClassFlags(CLASS_Abstract) || !Above.Track->SupportsType(SectionClass))
		{
			OutError = FString::Printf(TEXT("class '%s' is not a section of a '%s', write 'Section' for its own kind"), *Class, *KindText(Above));
			return false;
		}
		Out.Section = NewObject<UMovieSceneSection>(Above.Track, SectionClass, NAME_None, RF_Transactional);
	}
	if (!Out.Section)
	{
		OutError = FString::Printf(TEXT("a '%s' has no sections"), *KindText(Above));
		return false;
	}
	Out.Section->SetRange(Out.Section->GetSupportsInfiniteRange() ? TRange<FFrameNumber>::All() : Scene->GetPlaybackRange());
	Above.Track->Modify();
	Above.Track->AddSection(*Out.Section);
	return true;
}

bool FClaireonSequenceScript::RunValue(const FPlace& Place, const FString& Line, FString& OutError)
{
	FString Name;
	FString Value;
	bool bAdd = false;
	if (Line.StartsWith(TEXT("del ")))
	{
		Name = Line.Mid(4).TrimStartAndEnd();
	}
	else if (FClaireonTreeText::IsLink(Line))
	{
		OutError = TEXT("a sequence has no '<-' lines, write 'Name = value'");
		return false;
	}
	else
	{
		SplitLine(Line, Name, Value, bAdd);
	}
	const bool bOk = Place.IsRoot() ? RunRootValue(Name, Value, OutError)
		: Place.IsBinding() ? RunBindingValue(Place, Line, Name, Value, OutError)
		: Place.IsTrack() ? RunTrackValue(Place, Line, Name, Value, OutError)
		: RunSectionValue(Place, Line, Name, Value, bAdd, OutError);
	ValuesSet += bOk ? 1 : 0;
	return bOk;
}

bool FClaireonSequenceScript::RunRootValue(const FString& Name, const FString& Value, FString& OutError)
{
	if (Name.Equals(TEXT("Playback"), ESearchCase::IgnoreCase))
	{
		TRange<FFrameNumber> Range;
		if (!ParseRange(Value, Range, OutError))
		{
			return false;
		}
		if (!Range.GetLowerBound().IsClosed() || !Range.GetUpperBound().IsClosed())
		{
			OutError = TEXT("value of Playback needs both ends, like '0..150'");
			return false;
		}
		Scene->SetPlaybackRange(Range);
		return true;
	}
	if (Name.Equals(TEXT("DisplayRate"), ESearchCase::IgnoreCase))
	{
		FString Top = Value;
		FString Bottom = TEXT("1");
		Value.Split(TEXT("/"), &Top, &Bottom);
		const FFrameRate Rate(FCString::Atoi(*Top), FCString::Atoi(*Bottom));
		if (Rate.Numerator <= 0 || Rate.Denominator <= 0)
		{
			OutError = FString::Printf(TEXT("value '%s' is not a frame rate, write '30' or '30000/1001'"), *Value);
			return false;
		}
		if (Rate != Scene->GetDisplayRate() && (ValuesSet > 0 || New.Num() > 0))
		{
			OutError = TEXT("value: a new DisplayRate has to be the first line, the frames above were read at the old one");
			return false;
		}
		Scene->SetDisplayRate(Rate);
		return true;
	}
	if (Name.Equals(TEXT("Marks"), ESearchCase::IgnoreCase))
	{
		return SetMarks(Value, OutError);
	}
	OutError = FString::Printf(TEXT("property '%s' is not one of the sequence: Playback, DisplayRate, Marks"), *Name);
	return false;
}

bool FClaireonSequenceScript::RunBindingValue(const FPlace& Place, const FString& Line, const FString& Name, const FString& Value, FString& OutError)
{
	if (Name.Equals(TEXT("Name"), ESearchCase::IgnoreCase))
	{
		Scene->SetObjectDisplayName(Place.Binding, FText::FromString(Value.TrimQuotes()));
		return true;
	}
	if (Name.Equals(TEXT("Folder"), ESearchCase::IgnoreCase))
	{
		return SetFolder(Place, Value.TrimQuotes(), OutError);
	}
	if (WidgetBlueprint && Name.Equals(TEXT("Widget"), ESearchCase::IgnoreCase))
	{
		return BindWidget(Place.Binding, Value.TrimQuotes(), OutError);
	}
	if (Name.Equals(TEXT("Actor"), ESearchCase::IgnoreCase))
	{
		return Bind(Place.Binding, Value.TrimQuotes(), OutError);
	}
	if (Name.Equals(TEXT("Component"), ESearchCase::IgnoreCase))
	{
		return BindComponent(Place.Binding, Value.TrimQuotes(), OutError);
	}
	UObject* Template = TemplateOf(Place.Binding);
	if (Template && Name.StartsWith(TEXT("Template.")))
	{
		if (Original && !Scene->FindSpawnable(Place.Binding))
		{
			// The template is outside of the copied scene, so the line is tried on a copy of its own
			Template = DuplicateObject<UObject>(Template, GetTransientPackage());
		}
		return FClaireonPropertyText::Apply(Template, Line.StartsWith(TEXT("del ")) ? TEXT("del ") + Name.Mid(9) : Line.Mid(9), OutError);
	}
	OutError = FString::Printf(TEXT("property '%s' is not one of a %s"), *Name, Template ? TEXT("spawnable: Name, Folder, Template.<property>") : WidgetBlueprint ? TEXT("binding: Name, Folder, Widget") : TEXT("possessable: Name, Folder, Actor, Component"));
	return false;
}

bool FClaireonSequenceScript::Bind(const FGuid& Binding, const FString& Actors, FString& OutError)
{
	FMovieScenePossessable* Possessable = Scene->FindPossessable(Binding);
	if (!Possessable || Possessable->GetParent().IsValid() || TemplateOf(Binding))
	{
		OutError = TEXT("value Actor is only for a possessable that is not under another binding");
		return false;
	}
	if (Actors == BoundText(Binding))
	{
		return true;
	}
	UWorld* World = GEditor->GetEditorWorldContext().World();
	TArray<AActor*> Bound;
	for (const FString& Actor : SplitOutside(Actors == TEXT("None") ? FString() : Actors, TEXT(',')))
	{
		TArray<AActor*> Found;
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			if (It->GetActorLabel() == Actor || It->GetName() == Actor || It->GetPathName() == Actor || FPackageName::GetShortName(It->GetLevel()->GetPackage()) + TEXT(":") + It->GetName() == Actor)
			{
				Found.Add(*It);
			}
		}
		if (Found.Num() != 1)
		{
			OutError = FString::Printf(TEXT("value '%s': %s in the open level '%s'"), *Actor, Found.IsEmpty() ? TEXT("no actor has this label or name") : TEXT("several actors have this label, write 'Level:Name' of one"), *World->GetPackage()->GetName());
			return false;
		}
		Bound.Add(Found[0]);
	}
	Sequence->UnbindPossessableObjects(Binding);
	for (AActor* Each : Bound)
	{
		Sequence->BindPossessableObject(Binding, *Each, World);
		Possessable->SetPossessedObjectClass(Each->GetClass());
	}
	return true;
}

bool FClaireonSequenceScript::BindWidget(const FGuid& Binding, const FString& Name, FString& OutError)
{
	if (Name == BoundText(Binding))
	{
		return true;
	}
	FString Plain = Name;
	FWidgetAnimationBinding Bound;
	const bool bSlot = Plain.RemoveFromEnd(TEXT(".Slot"));
	Bound.bIsRootWidget = Plain == TEXT("self");
	const UWidget* Widget = Bound.bIsRootWidget ? nullptr : WidgetTree->FindWidget(FName(*Plain));
	if (!Bound.bIsRootWidget && (!Widget || (bSlot && !Widget->Slot)))
	{
		OutError = FString::Printf(TEXT("value '%s': %s"), *Name, Widget ? TEXT("the widget is in no panel, so it has no slot") : TEXT("no widget has this name"));
		return false;
	}
	Bound.AnimationGuid = Binding;
	Bound.WidgetName = Widget ? Widget->GetFName() : WidgetBlueprint->GetFName();
	Bound.SlotWidgetName = bSlot ? Widget->Slot->GetFName() : NAME_None;
	const UClass* Class = bSlot ? Widget->Slot->GetClass() : Widget ? Widget->GetClass() : WidgetBlueprint->GeneratedClass.Get();
	Scene->FindPossessable(Binding)->SetPossessedObjectClass(const_cast<UClass*>(Class));
	UWidgetAnimation* Animation = CastChecked<UWidgetAnimation>(Sequence);
	Animation->AnimationBindings.RemoveAll([&Binding](const FWidgetAnimationBinding& Each) { return Each.AnimationGuid == Binding; });
	Animation->AnimationBindings.Add(Bound);
	return true;
}

bool FClaireonSequenceScript::BindComponent(const FGuid& Binding, const FString& Name, FString& OutError)
{
	const FGuid Actor = ParentOf(Binding);
	if (!Actor.IsValid())
	{
		OutError = TEXT("value Component is only for a possessable under the binding of its actor");
		return false;
	}
	if (Name == BoundText(Binding))
	{
		return true;
	}
	UObject* Parent = nullptr;
	UObject* Component = FindComponent(Actor, Name, Parent);
	if (!Component)
	{
		OutError = Parent ? FString::Printf(TEXT("value '%s' is not a component of '%s'"), *Name, *Parent->GetName()) : FString::Printf(TEXT("value '%s': the level of the actor above is not open"), *Name);
		return false;
	}
	Sequence->UnbindPossessableObjects(Binding);
	Sequence->BindPossessableObject(Binding, *Component, Parent);
	Scene->FindPossessable(Binding)->SetPossessedObjectClass(Component->GetClass());
	return true;
}

bool FClaireonSequenceScript::RunTrackValue(const FPlace& Place, const FString& Line, const FString& Name, const FString& Value, FString& OutError)
{
	UMovieScenePropertyTrack* PropertyTrack = Cast<UMovieScenePropertyTrack>(Place.Track);
	if (PropertyTrack && Name.Equals(TEXT("Property"), ESearchCase::IgnoreCase))
	{
		if (PropertyTrack->GetPropertyPath() == *Value)
		{
			return true;
		}
		TArray<FString> Parts;
		Value.ParseIntoArray(Parts, TEXT("."));
		if (Parts.IsEmpty())
		{
			OutError = TEXT("value of Property is the name of a property of the bound object");
			return false;
		}
		const UObject* Template = TemplateOf(Place.Binding);
		const FMovieScenePossessable* Possessable = Scene->FindPossessable(Place.Binding);
		const UClass* Class = Template ? Template->GetClass() : Possessable ? Possessable->GetPossessedObjectClass() : nullptr;
		const FProperty* Property = Class ? Class->FindPropertyByName(*Parts[0]) : nullptr;
		if (Class && !Property)
		{
			OutError = FString::Printf(TEXT("property '%s' is not in the class '%s' of the binding"), *Parts[0], *ClassText(Class));
			return false;
		}
		for (int32 Part = 1; Part < Parts.Num(); ++Part)
		{
			const FStructProperty* Inner = CastField<FStructProperty>(Property);
			Property = Inner ? Inner->Struct->FindPropertyByName(*Parts[Part]) : nullptr;
		}
		PropertyTrack->SetPropertyNameAndPath(*Parts.Last(), Value);
		const FByteProperty* Byte = CastField<FByteProperty>(Property);
		const FEnumProperty* Enum = CastField<FEnumProperty>(Property);
		if (UMovieSceneByteTrack* ByteTrack = Cast<UMovieSceneByteTrack>(PropertyTrack))
		{
			ByteTrack->SetEnum(Byte ? Byte->Enum.Get() : Enum ? Enum->GetEnum() : nullptr);
		}
		if (UMovieSceneEnumTrack* EnumTrack = Enum ? Cast<UMovieSceneEnumTrack>(PropertyTrack) : nullptr)
		{
			EnumTrack->SetEnum(Enum->GetEnum());
		}
		const FIntProperty* Size = FindFProperty<FIntProperty>(PropertyTrack->GetClass(), TEXT("NumChannelsUsed"));
		const FStructProperty* Vector = CastField<FStructProperty>(Property);
		int32 Count = 0;
		for (TFieldIterator<FNumericProperty> It(Vector ? Vector->Struct.Get() : nullptr); Size && Vector && It; ++It)
		{
			++Count;
		}
		if (Count >= 2 && Count <= 4)
		{
			Size->SetPropertyValue_InContainer(PropertyTrack, Count);
		}
		return true;
	}
	UMovieSceneNameableTrack* Nameable = Cast<UMovieSceneNameableTrack>(Place.Track);
	if (Nameable && Name.Equals(TEXT("DisplayName"), ESearchCase::IgnoreCase))
	{
		Nameable->SetDisplayName(FText::FromString(Value.TrimQuotes()));
		return true;
	}
	if (Name.Equals(TEXT("Folder"), ESearchCase::IgnoreCase))
	{
		return SetFolder(Place, Value.TrimQuotes(), OutError);
	}
	if (Name.Equals(TEXT("Disabled"), ESearchCase::IgnoreCase))
	{
		Place.Track->SetEvalDisabled(Value.ToBool());
		return true;
	}
	return FClaireonPropertyText::Apply(Place.Track, Line, OutError);
}

bool FClaireonSequenceScript::RunSectionValue(const FPlace& Place, const FString& Line, const FString& Name, const FString& Value, bool bAdd, FString& OutError)
{
	UMovieSceneSection* Section = Place.Section;
	const bool bDelete = Line.StartsWith(TEXT("del "));
	TArray<FChannel> All = Channels(Section);
	TArray<TSharedPtr<FStructOnScope>> Copies;
	UMovieSceneSection* Twin = Original && All.IsEmpty() ? FindObject<UMovieSceneSection>(Original->GetMovieScene(), *Section->GetPathName(Scene)) : nullptr;
	if (Twin)
	{
		// The rig of a copied section is not running and gives no channels, the lines are tried on copies of the real ones
		All = Channels(Twin);
		for (FChannel& Each : All)
		{
			Copies.Add(MakeShared<FStructOnScope>(Each.Struct));
			Each.Struct->CopyScriptStruct(Copies.Last()->GetStructMemory(), Each.Data);
			Each.Data = reinterpret_cast<FMovieSceneChannel*>(Copies.Last()->GetStructMemory());
		}
	}
	const auto FindChannel = [&](const FString& Channel)
	{
		const FChannel* Found = All.FindByPredicate([&Channel](const FChannel& Each) { return Each.Name.Equals(Channel, ESearchCase::IgnoreCase); });
		if (!Found)
		{
			TArray<FString> Texts;
			for (const FChannel& Each : All)
			{
				Texts.Add(Each.Name.IsEmpty() ? TEXT("(no name, write 'Keys =')") : Each.Name);
			}
			OutError = FString::Printf(TEXT("property '%s' has no keys here. Channels: %s"), *Channel, Texts.IsEmpty() ? TEXT("none") : *FString::Join(Texts, TEXT(", ")));
		}
		return Found;
	};

	if (Name == TEXT("Keys") || Name.StartsWith(TEXT("Keys.")) || Name.StartsWith(TEXT("Keys[")))
	{
		FString Channel = Name.Mid(4);
		FString Frame;
		if (bDelete && (!Channel.EndsWith(TEXT("]")) || !Channel.LeftChop(1).Split(TEXT("["), &Channel, &Frame, ESearchCase::CaseSensitive, ESearchDir::FromEnd)))
		{
			OutError = TEXT("value line to remove a key is 'del Keys.Name[frame]'");
			return false;
		}
		Channel.RemoveFromStart(TEXT("."));
		if (!bDelete && !All.ContainsByPredicate([&Channel](const FChannel& Each) { return Each.Name.Equals(Channel, ESearchCase::IgnoreCase); }) && AddParameter(Section, Channel))
		{
			All = Channels(Section);
		}
		const FChannel* Found = FindChannel(Channel);
		return Found && (bDelete ? RemoveKey(*Found, Section, Frame, OutError) : RunKeys(*Found, Section, Value, bAdd, OutError));
	}
	if (bDelete)
	{
		return FClaireonPropertyText::Apply(Section, Line, OutError);
	}
	if (Name == TEXT("Range"))
	{
		TRange<FFrameNumber> Range;
		if (!ParseRange(Value, Range, OutError))
		{
			return false;
		}
		if (Range == Section->GetRange())
		{
			return true;
		}
		if (!Section->GetSupportsInfiniteRange() && (!Range.GetLowerBound().IsClosed() || !Range.GetUpperBound().IsClosed()))
		{
			OutError = FString::Printf(TEXT("value '%s': this section needs both ends, like '0..150'"), *Value);
			return false;
		}
		Section->SetRange(Range);
		return true;
	}
	if (Name == TEXT("EaseIn") || Name == TEXT("EaseOut"))
	{
		FFrameNumber Frames;
		const bool bNone = Value == TEXT("None");
		if (!bNone && !ParseFrame(Value, Frames, OutError))
		{
			return false;
		}
		const bool bIn = Name == TEXT("EaseIn");
		(bIn ? Section->Easing.bManualEaseIn : Section->Easing.bManualEaseOut) = !bNone;
		(bIn ? Section->Easing.ManualEaseInDuration : Section->Easing.ManualEaseOutDuration) = Frames.Value;
		Section->MarkAsChanged();
		return true;
	}
	if (Name == TEXT("Row"))
	{
		Section->SetRowIndex(FMath::Max(0, FCString::Atoi(*Value)));
		return true;
	}
	if (Name == TEXT("Blend"))
	{
		const int64 Blend = StaticEnum<EMovieSceneBlendType>()->GetValueByNameString(Value);
		if (Blend == INDEX_NONE || !Section->GetSupportedBlendTypes().Contains(static_cast<EMovieSceneBlendType>(Blend)))
		{
			OutError = FString::Printf(TEXT("value '%s' is not a blend type of this section"), *Value);
			return false;
		}
		Section->SetBlendType(static_cast<EMovieSceneBlendType>(Blend));
		return true;
	}
	if (Name.StartsWith(TEXT("Infinity")))
	{
		const FChannel* Found = FindChannel(Name.Mid(9));
		TArray<FString> Sides;
		Value.ParseIntoArray(Sides, TEXT(","));
		if (!Found || Sides.Num() != 2)
		{
			OutError = Found ? TEXT("value of Infinity is what comes before and after the keys, like 'Constant, Cycle'") : OutError;
			return false;
		}
		const TCHAR* Properties[] = { TEXT("PreInfinityExtrap"), TEXT("PostInfinityExtrap") };
		for (int32 Side = 0; Side < 2; ++Side)
		{
			const FByteProperty* Property = FindFProperty<FByteProperty>(Found->Struct, Properties[Side]);
			const int64 Mode = Property && Property->Enum ? Property->Enum->GetValueByNameString(TEXT("RCCE_") + Sides[Side].TrimStartAndEnd()) : INDEX_NONE;
			if (Mode == INDEX_NONE)
			{
				OutError = FString::Printf(TEXT("value '%s' is not one of Cycle, CycleWithOffset, Oscillate, Linear, Constant"), *Sides[Side]);
				return false;
			}
			Property->SetPropertyValue_InContainer(Found->Data, static_cast<uint8>(Mode));
		}
		Section->MarkAsChanged();
		return true;
	}

	// A binding or an event that is a value of the section
	const FStructProperty* Property = FindFProperty<FStructProperty>(Section->GetClass(), *Name);
	if (Property && (Property->Struct == FMovieSceneEvent::StaticStruct() || (Property->Struct == FMovieSceneObjectBindingID::StaticStruct() && !Value.StartsWith(TEXT("(")))))
	{
		if (!ParseValue(Property, Property->ContainerPtrToValuePtr<void>(Section), Value, FChannel(), Section, OutError))
		{
			return false;
		}
		Section->MarkAsChanged();
		return true;
	}
	const FString ChannelName = Name == TEXT("Default") ? FString() : Name;
	const FChannel* Channel = All.FindByPredicate([&ChannelName](const FChannel& Each) { return Each.Name.Equals(ChannelName, ESearchCase::IgnoreCase); });
	if (!Channel)
	{
		UMovieSceneAudioSection* Audio = Cast<UMovieSceneAudioSection>(Section);
		USoundBase* OldSound = Audio ? Audio->GetSound() : nullptr;
		if (FClaireonPropertyText::Apply(Section, Line, OutError))
		{
			if (Audio && Audio->GetSound() && Audio->GetSound() != OldSound)
			{
				// Makes the channels of its inputs
				Audio->SetSound(Audio->GetSound());
			}
			return true;
		}
		if (AddParameter(Section, ChannelName))
		{
			OutError.Reset();
			return RunSectionValue(Place, Line, Name, Value, bAdd, OutError);
		}
		FString Channels;
		for (const FChannel& Each : All)
		{
			Channels += (Channels.IsEmpty() ? TEXT("") : TEXT(", ")) + Each.Name;
		}
		OutError += Channels.IsEmpty() ? FString() : TEXT(". Channels: ") + Channels;
		return false;
	}

	const FProperty* Default = Channel->Struct->FindPropertyByName(TEXT("DefaultValue"));
	const FBoolProperty* Has = FindFProperty<FBoolProperty>(Channel->Struct, TEXT("bHasDefaultValue"));
	if (!Default)
	{
		OutError = FString::Printf(TEXT("property '%s' takes only keys, like 'Keys.%s = 0: ...'"), *Name, *Name);
		return false;
	}
	FStructOnScope Changed(Channel->Struct);
	Channel->Struct->CopyScriptStruct(Changed.GetStructMemory(), Channel->Data);
	void* DefaultValue = Default->ContainerPtrToValuePtr<void>(Changed.GetStructMemory());
	const bool bNone = Value == TEXT("None");
	if (bNone)
	{
		Default->ClearValue(DefaultValue);
	}
	else if (!ParseValue(Default, DefaultValue, Value, *Channel, Section, OutError))
	{
		return false;
	}
	if (Has)
	{
		Has->SetPropertyValue_InContainer(Changed.GetStructMemory(), !bNone);
	}
	Store(*Channel, Section, Changed.GetStructMemory());
	return true;
}

bool FClaireonSequenceScript::AddParameter(UMovieSceneSection* Section, const FString& Channel)
{
	UMovieSceneParameterSection* Parameters = Cast<UMovieSceneParameterSection>(Section);
	UMovieSceneComponentMaterialParameterSection* Material = Cast<UMovieSceneComponentMaterialParameterSection>(Section);
	if ((!Parameters && !Material) || Channel.IsEmpty())
	{
		return false;
	}
	TSet<FString> Old;
	for (const FChannel& Each : Channels(Section))
	{
		Old.Add(Each.Name);
	}
	FString Name = Channel;
	FString Part;
	Channel.Split(TEXT("."), &Name, &Part, ESearchCase::CaseSensitive, ESearchDir::FromEnd);
	const FFrameNumber Frame = Section->HasStartFrame() ? Section->GetInclusiveStartFrame() : FFrameNumber(0);
	const bool bColor = Part == TEXT("R") || Part == TEXT("G") || Part == TEXT("B") || Part == TEXT("A");
	if (Material)
	{
		// Parameters of layers have a longer path, they come from the editor
		if ((!Part.IsEmpty() && !bColor) || Name.Contains(TEXT(".")))
		{
			return false;
		}
		if (bColor)
		{
			Material->AddColorParameterKey(FMaterialParameterInfo(*Name), Frame, FLinearColor::Black, FString(), FString());
		}
		else
		{
			Material->AddScalarParameterKey(FMaterialParameterInfo(*Name), Frame, 0.0f, FString(), FString());
		}
	}
	else if (Part.IsEmpty())
	{
		Parameters->AddScalarParameterKey(*Name, Frame, 0.0f);
	}
	else if (bColor)
	{
		Parameters->AddColorParameterKey(*Name, Frame, FLinearColor::Black);
	}
	else if (Part == TEXT("X") || Part == TEXT("Y") || Part == TEXT("Z"))
	{
		Parameters->AddVectorParameterKey(*Name, Frame, FVector::ZeroVector);
	}
	else
	{
		return false;
	}
	// Only the channels are wanted, not the key that made them
	bool bAdded = false;
	for (const FChannel& Each : Channels(Section))
	{
		if (!Old.Contains(Each.Name))
		{
			Each.Data->Reset();
			bAdded = true;
		}
	}
	if (bAdded)
	{
		NewParameters.Add(Name);
	}
	return bAdded;
}

void FClaireonSequenceScript::Store(const FChannel& Channel, UMovieSceneSection* Section, const void* From)
{
	Section->Modify();
	Channel.Data->Reset();
	for (TFieldIterator<FProperty> It(Channel.Struct); It; ++It)
	{
		if (!It->HasAnyPropertyFlags(CPF_Transient))
		{
			It->CopyCompleteValue_InContainer(Channel.Data, From);
		}
	}
	if (Channel.Struct->IsChildOf(FMovieSceneFloatChannel::StaticStruct()))
	{
		static_cast<FMovieSceneFloatChannel*>(Channel.Data)->AutoSetTangents();
	}
	else if (Channel.Struct->IsChildOf(FMovieSceneDoubleChannel::StaticStruct()))
	{
		static_cast<FMovieSceneDoubleChannel*>(Channel.Data)->AutoSetTangents();
	}
	Section->MarkAsChanged();
}

bool FClaireonSequenceScript::RunKeys(const FChannel& Channel, UMovieSceneSection* Section, const FString& Keys, bool bAdd, FString& OutError)
{
	const FArrayProperty* TimesProperty = KeyArray(Channel.Struct, TEXT("KeyTimes"));
	const FArrayProperty* ValuesProperty = KeyArray(Channel.Struct, TEXT("KeyValues"));
	if (!TimesProperty || !ValuesProperty)
	{
		OutError = FString::Printf(TEXT("property '%s' takes no keys"), *Channel.Name);
		return false;
	}
	if (!bAdd && Keys == KeysText(Channel, Section))
	{
		return true;
	}
	FStructOnScope Changed(Channel.Struct);
	Channel.Struct->CopyScriptStruct(Changed.GetStructMemory(), Channel.Data);
	FScriptArrayHelper Times(TimesProperty, TimesProperty->ContainerPtrToValuePtr<void>(Changed.GetStructMemory()));
	FScriptArrayHelper Values(ValuesProperty, ValuesProperty->ContainerPtrToValuePtr<void>(Changed.GetStructMemory()));
	if (!bAdd)
	{
		Times.EmptyValues();
		Values.EmptyValues();
	}
	for (const FString& Key : SplitOutside(Keys, TEXT('|')))
	{
		FString FrameWord;
		FString Value;
		FFrameNumber Frame;
		if (!Key.Split(TEXT(":"), &FrameWord, &Value))
		{
			OutError = FString::Printf(TEXT("value '%s' is not a key, write 'frame: value' with ' | ' between keys"), *Key);
			return false;
		}
		FString LastWord;
		TArray<FString> FrameWords = { FrameWord };
		if (FrameWord.Split(TEXT(".."), &FrameWord, &LastWord))
		{
			FrameWords.Reset();
			for (int32 Each = FCString::Atoi(*FrameWord); Each <= FCString::Atoi(*LastWord) && FrameWords.Num() < 100000; ++Each)
			{
				FrameWords.Add(FString::FromInt(Each));
			}
		}
		for (const FString& Word : FrameWords)
		{
			if (!ParseFrame(Word, Frame, OutError))
			{
				return false;
			}
			int32 Index = Times.Num();
			while (Index > 0 && *reinterpret_cast<const FFrameNumber*>(Times.GetRawPtr(Index - 1)) >= Frame)
			{
				--Index;
			}
			if (Index == Times.Num() || *reinterpret_cast<const FFrameNumber*>(Times.GetRawPtr(Index)) != Frame)
			{
				Times.InsertValues(Index);
				Values.InsertValues(Index);
				*reinterpret_cast<FFrameNumber*>(Times.GetRawPtr(Index)) = Frame;
			}
			if (!ParseValue(ValuesProperty->Inner, Values.GetRawPtr(Index), Value.TrimStartAndEnd(), Channel, Section, OutError))
			{
				return false;
			}
		}
	}
	Store(Channel, Section, Changed.GetStructMemory());
	return true;
}

bool FClaireonSequenceScript::RemoveKey(const FChannel& Channel, UMovieSceneSection* Section, const FString& FrameWord, FString& OutError)
{
	FFrameNumber Frame;
	const FArrayProperty* TimesProperty = KeyArray(Channel.Struct, TEXT("KeyTimes"));
	const FArrayProperty* ValuesProperty = KeyArray(Channel.Struct, TEXT("KeyValues"));
	if (!TimesProperty || !ValuesProperty || !ParseFrame(FrameWord, Frame, OutError))
	{
		return false;
	}
	FStructOnScope Changed(Channel.Struct);
	Channel.Struct->CopyScriptStruct(Changed.GetStructMemory(), Channel.Data);
	FScriptArrayHelper Times(TimesProperty, TimesProperty->ContainerPtrToValuePtr<void>(Changed.GetStructMemory()));
	FScriptArrayHelper Values(ValuesProperty, ValuesProperty->ContainerPtrToValuePtr<void>(Changed.GetStructMemory()));
	for (int32 Index = 0; Index < Times.Num(); ++Index)
	{
		if (*reinterpret_cast<const FFrameNumber*>(Times.GetRawPtr(Index)) == Frame)
		{
			Times.RemoveValues(Index);
			Values.RemoveValues(Index);
			Store(Channel, Section, Changed.GetStructMemory());
			bEvents |= Channel.Struct->GetName().Contains(TEXT("Event"));
			return true;
		}
	}
	OutError = FString::Printf(TEXT("value: no key at frame %s. Keys: %s"), *FrameWord, *KeysText(Channel, Section));
	return false;
}

bool FClaireonSequenceScript::ParseValue(const FProperty* Property, void* Value, const FString& Text, const FChannel& Channel, UMovieSceneSection* Section, FString& OutError)
{
	const FStructProperty* StructProperty = CastField<FStructProperty>(Property);
	const UScriptStruct* Struct = StructProperty ? StructProperty->Struct.Get() : nullptr;
	const double TicksPerSecond = Scene->GetTickResolution().AsDecimal();
	if (Struct == FMovieSceneFloatValue::StaticStruct())
	{
		return ParseCurve(Text, *static_cast<FMovieSceneFloatValue*>(Value), TicksPerSecond, OutError);
	}
	if (Struct == FMovieSceneDoubleValue::StaticStruct())
	{
		return ParseCurve(Text, *static_cast<FMovieSceneDoubleValue*>(Value), TicksPerSecond, OutError);
	}
	if (Struct == FMovieSceneEvent::StaticStruct())
	{
		return ParseEvent(Text, *static_cast<FMovieSceneEvent*>(Value), Section, OutError);
	}
	if (Struct == FMovieSceneObjectPathChannelKeyValue::StaticStruct())
	{
		UObject* Object = Text == TEXT("None") ? nullptr : FSoftObjectPath(Text.TrimQuotes()).TryLoad();
		if (!Object && Text != TEXT("None"))
		{
			OutError = FString::Printf(TEXT("failed to load '%s'"), *Text);
			return false;
		}
		*static_cast<FMovieSceneObjectPathChannelKeyValue*>(Value) = FMovieSceneObjectPathChannelKeyValue(Object);
		return true;
	}
	const bool bReference = Struct == FMovieSceneActorReferenceKey::StaticStruct();
	if ((bReference || Struct == FMovieSceneObjectBindingID::StaticStruct()) && !Text.StartsWith(TEXT("(")))
	{
		FPlace Place;
		if (Text != TEXT("None") && (!Text.StartsWith(TEXT("#")) || !Find(Text.Mid(1), Place, OutError) || !Place.IsBinding()))
		{
			OutError = OutError.IsEmpty() ? FString::Printf(TEXT("value '%s' is not a binding, write '#name' or '#id' of one"), *Text) : OutError;
			return false;
		}
		const FMovieSceneObjectBindingID Id = Place.IsBinding() ? FMovieSceneObjectBindingID(UE::MovieScene::FRelativeObjectBindingID(Place.Binding)) : FMovieSceneObjectBindingID();
		if (bReference)
		{
			*static_cast<FMovieSceneActorReferenceKey*>(Value) = FMovieSceneActorReferenceKey(Id);
		}
		else
		{
			*static_cast<FMovieSceneObjectBindingID*>(Value) = Id;
		}
		return true;
	}
	const FObjectProperty* EnumOf = Property->IsA<FByteProperty>() && Channel.Struct ? FindFProperty<FObjectProperty>(Channel.Struct, TEXT("Enum")) : nullptr;
	if (const UEnum* Enum = EnumOf ? Cast<UEnum>(EnumOf->GetObjectPropertyValue_InContainer(Channel.Data)) : nullptr)
	{
		const int64 Number = Enum->GetValueByNameString(Text);
		if (Number == INDEX_NONE && !Text.IsNumeric())
		{
			OutError = FString::Printf(TEXT("value '%s' is not in the enum %s"), *Text, *Enum->GetName());
			return false;
		}
		*static_cast<uint8*>(Value) = static_cast<uint8>(Number == INDEX_NONE ? FCString::Atoi(*Text) : Number);
		return true;
	}
	if (const FStrProperty* String = CastField<FStrProperty>(Property))
	{
		String->SetPropertyValue(Value, Unquote(Text));
		return true;
	}
	const FNumericProperty* Numeric = CastField<FNumericProperty>(Property);
	if (Numeric && Numeric->IsFloatingPoint() && IsNumber(Text))
	{
		Numeric->SetFloatingPointPropertyValue(Value, FCString::Atod(*Text));
		return true;
	}
	const TCHAR* End = Property->ImportText_Direct(*Text, Value, Section, PPF_None);
	if (!End || (*End && !FString(End).TrimStartAndEnd().IsEmpty()) || (Numeric && !Text.IsNumeric()))
	{
		OutError = FString::Printf(TEXT("value '%s' does not fit the type %s"), *Text, *Property->GetCPPType());
		return false;
	}
	return true;
}

bool FClaireonSequenceScript::ParseEvent(const FString& Text, FMovieSceneEvent& Event, UMovieSceneSection* Section, FString& OutError)
{
	UMovieSceneEventSectionBase* EventSection = Cast<UMovieSceneEventSectionBase>(Section);
	if (!EventSection)
	{
		OutError = TEXT("value: only event sections call events");
		return false;
	}
	bEvents = true;
	FString Name = Text;
	FString Payload;
	if (Text.EndsWith(TEXT(")")) && Text.Split(TEXT("("), &Name, &Payload))
	{
		Payload.LeftChopInline(1);
	}
	Name = Name.TrimStartAndEnd().TrimQuotes();
	Event = FMovieSceneEvent();
	if (Name == TEXT("None"))
	{
		return true;
	}
	if (Name.IsEmpty() || Name.Contains(TEXT("\"")) || Name.Contains(TEXT("(")) || Name.Contains(TEXT("=")))
	{
		OutError = FString::Printf(TEXT("value '%s' is not an event, write 'Name' or 'Name(Pin=value)'"), *Text);
		return false;
	}

	UBlueprint* Blueprint = Director();
	UK2Node* Node = nullptr;
	for (UEdGraph* Graph : Blueprint ? Blueprint->UbergraphPages : TArray<TObjectPtr<UEdGraph>>())
	{
		TArray<UK2Node_CustomEvent*> Events;
		Graph->GetNodesOfClass(Events);
		UK2Node_CustomEvent** Found = Events.FindByPredicate([&Name](const UK2Node_CustomEvent* Each) { return Each->CustomFunctionName == *Name; });
		Node = Found ? *Found : Node;
	}
	for (UEdGraph* Graph : Blueprint ? Blueprint->FunctionGraphs : TArray<TObjectPtr<UEdGraph>>())
	{
		TArray<UK2Node_FunctionEntry*> Entries;
		Graph->GetNodesOfClass(Entries);
		Node = Graph->GetName() == Name && Entries.Num() > 0 ? Entries[0] : Node;
	}

	for (const FString& Part : SplitOutside(Payload, TEXT(',')))
	{
		FString Pin;
		FString Value;
		if (!Part.Split(TEXT("="), &Pin, &Value) || !Node || !Node->FindPin(*Pin.TrimStartAndEnd()))
		{
			OutError = Node ? FString::Printf(TEXT("value '%s' of event '%s' is not 'Pin=value' of a pin it has"), *Part, *Name) : FString::Printf(TEXT("value: event '%s' is new and has no pins, make them in the director Blueprint with bp_apply_delta first"), *Name);
			return false;
		}
		FMovieSceneEventPayloadVariable& Variable = Event.PayloadVariables.Add(*Pin.TrimStartAndEnd());
		Variable.Value = Unquote(Value.TrimStartAndEnd());
		if (Variable.Value.StartsWith(TEXT("/")))
		{
			Variable.ObjectValue = FSoftObjectPath(Variable.Value);
		}
	}
	if (Original)
	{
		// The copy only checks the words
		Event.WeakEndpoint = Node;
		return true;
	}

	FMovieSceneDirectorBlueprintEndpointDefinition Definition = FMovieSceneEventUtils::GenerateEventDefinition(EventSection->GetTypedOuter<UMovieSceneTrack>());
	if (!Node)
	{
		const FMovieSceneSequenceEditor* Editor = FMovieSceneSequenceEditor::Find(Sequence);
		Blueprint = Editor ? Editor->GetOrCreateDirectorBlueprint(Sequence) : nullptr;
		if (!Blueprint)
		{
			OutError = TEXT("value: this sequence has no director Blueprint for events");
			return false;
		}
		Blueprint->Modify();
		Definition.EndpointName = Name;
		Node = FMovieSceneDirectorBlueprintUtils::CreateEventEndpoint(Blueprint, Definition);
		NewEvents.Add(Name);
		NewEventGraph = Definition.GraphName;
	}
	FMovieSceneEventUtils::BindEventSectionToBlueprint(EventSection, Blueprint);
	FMovieSceneEventUtils::SetEndpoint(&Event, EventSection, Node, FMovieSceneDirectorBlueprintUtils::FindCallTargetPin(Node, Definition.PossibleCallTargetClass));
	return true;
}

bool FClaireonSequenceScript::Remove(const FString& Text, FString& OutError)
{
	FPlace Place;
	if (!Find(Text, Place, OutError))
	{
		return false;
	}
	++Removed;
	if (Place.Section)
	{
		bEvents |= Place.Section->IsA<UMovieSceneEventSectionBase>();
		Place.Track->Modify();
		Place.Track->RemoveSection(*Place.Section);
	}
	else if (Place.Track == Scene->GetCameraCutTrack() && Place.Track)
	{
		Scene->RemoveCameraCutTrack();
	}
	else if (Place.Track)
	{
		bEvents |= Place.Track->IsA<UMovieSceneEventTrack>();
		Scene->RemoveTrack(*Place.Track);
	}
	else
	{
		RemoveBinding(Place.Binding);
	}
	New.RemoveAll([&Place](const FPlace& Each) { return Place.IsBinding() ? Each.Binding == Place.Binding : Each.Track == Place.Track && (!Place.Section || Each.Section == Place.Section); });
	return true;
}

void FClaireonSequenceScript::RemoveBinding(const FGuid& Binding)
{
	TArray<FGuid> Children;
	for (const FMovieSceneBinding& Child : const_cast<const UMovieScene*>(Scene)->GetBindings())
	{
		if (ParentOf(Child.GetObjectGuid()) == Binding)
		{
			Children.Add(Child.GetObjectGuid());
		}
	}
	for (const FGuid& Child : Children)
	{
		RemoveBinding(Child);
	}
	if (!Scene->RemoveSpawnable(Binding))
	{
		Scene->RemovePossessable(Binding);
	}
	Sequence->UnbindPossessableObjects(Binding);
}

bool FClaireonSequenceScript::Complete(FString& OutError)
{
	for (const FPlace& Place : New)
	{
		if (WidgetBlueprint && Place.IsBinding() && BoundText(Place.Binding).IsEmpty())
		{
			OutError = FString::Printf(TEXT("no widget has the name '%s', write 'Widget = Name' under the binding"), *BindingName(Place.Binding));
			return false;
		}
		const UMovieScenePropertyTrack* PropertyTrack = Place.IsTrack() ? Cast<UMovieScenePropertyTrack>(Place.Track) : nullptr;
		const bool bNoProperty = PropertyTrack && !Place.Binding.IsValid() && (PropertyTrack->IsA<UMovieSceneFadeTrack>() || PropertyTrack->IsA<UMovieSceneSlomoTrack>());
		if (PropertyTrack && !bNoProperty && PropertyTrack->GetPropertyPath().IsNone())
		{
			OutError = FString::Printf(TEXT("property track '%s' under '%s' needs a line 'Property = Name'"), *KindText(Place), *BindingName(Place.Binding));
			return false;
		}
		if (Place.IsBinding() && Scene->FindSpawnable(Place.Binding) && !Scene->FindTrack<UMovieSceneSpawnTrack>(Place.Binding))
		{
			UMovieSceneTrack* Track = Scene->AddTrack(UMovieSceneSpawnTrack::StaticClass(), Place.Binding);
			Track->AddSection(*Track->CreateNewSection());
		}
	}
	return true;
}

void FClaireonSequenceScript::Finish()
{
	Scene->MarkAsChanged();
	Sequence->MarkPackageDirty();
	UBlueprint* Blueprint = bEvents ? Director() : nullptr;
	if (Blueprint)
	{
		FBlueprintEditorUtils::MarkBlueprintAsStructurallyModified(Blueprint);
		FKismetEditorUtilities::CompileBlueprint(Blueprint);
	}
	IAssetEditorInstance* Editor = GEditor->GetEditorSubsystem<UAssetEditorSubsystem>()->FindEditorForAsset(Sequence, false);
	if (Editor && Editor->GetEditorName() == TEXT("LevelSequenceEditor"))
	{
		const TSharedPtr<ISequencer> Sequencer = static_cast<ILevelSequenceEditorToolkit*>(Editor)->GetSequencer();
		if (Sequencer)
		{
			Sequencer->NotifyMovieSceneDataChanged(EMovieSceneDataChangeType::MovieSceneStructureItemsChanged);
		}
	}
}

FString FClaireonSequenceScript::Report() const
{
	Ids.Reset();
	for (const FPlace& Place : All())
	{
		Ids.Add(FullId(Place));
	}
	FString Out = FString::Printf(TEXT("%d part(s) added, %d value(s) set, %d part(s) removed"), New.Num(), ValuesSet, Removed);
	for (const FPlace& Place : New)
	{
		Out += FString::Printf(TEXT("\n%s #%s"), Place.IsBinding() ? *BindingName(Place.Binding) : *KindText(Place), *ShortId(Place));
	}
	if (!NewEvents.IsEmpty())
	{
		Out += TEXT("\nnew events in the director Blueprint, empty: ") + FString::Join(NewEvents, TEXT(", ")) + FString::Printf(TEXT(". Fill them with bp_apply_delta on the same asset path, graph_name '%s'"), *NewEventGraph);
	}
	if (!NewParameters.IsEmpty())
	{
		Out += TEXT("\nnew parameters, the names are not checked: ") + FString::Join(NewParameters, TEXT(", "));
	}
	const UBlueprint* Blueprint = bEvents ? Director() : nullptr;
	if (Blueprint && Blueprint->Status == BS_Error)
	{
		Out += TEXT("\nthe director Blueprint does NOT compile, bp_get_graph on the same asset path shows it");
	}
	return Out;
}
