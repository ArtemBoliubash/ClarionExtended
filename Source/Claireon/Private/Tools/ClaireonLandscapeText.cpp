// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonLandscapeText.h"
#include "Tools/ClaireonAssetUtils.h"
#include "Tools/ClaireonPropertyText.h"
#include "ActorEditorUtils.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "HAL/FileManager.h"
#include "ILandscapeSplineInterface.h"
#include "Landscape.h"
#include "LandscapeDataAccess.h"
#include "LandscapeEdit.h"
#include "LandscapeEditLayer.h"
#include "LandscapeImportHelper.h"
#include "LandscapeInfo.h"
#include "LandscapeLayerInfoObject.h"
#include "LandscapeSplineActor.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"
#include "LandscapeSplinesComponent.h"
#include "LandscapeSubsystem.h"
#include "LandscapeUtils.h"
#include "Misc/PackageName.h"
#include "WorldPartition/WorldPartition.h"

ULandscapeInfo* FClaireonLandscapeText::Find(UWorld* World, const FString& Name, FString& OutError)
{
	TArray<ALandscape*> All;
	TArray<FString> Labels;
	for (TActorIterator<ALandscape> It(World); It; ++It)
	{
		if (It->GetLandscapeInfo())
		{
			All.Add(*It);
			Labels.Add(It->GetActorLabel());
			if (It->GetActorLabel() == Name || It->GetName() == Name)
			{
				return It->GetLandscapeInfo();
			}
		}
	}
	if (Name.IsEmpty() && All.Num() == 1)
	{
		return All[0]->GetLandscapeInfo();
	}
	OutError = All.IsEmpty() ? FString(TEXT("[unknown-landscape] the level has no landscape, 'create Name size 505' makes one"))
		: FString::Printf(TEXT("[unknown-landscape] %s, the level has: %s"), Name.IsEmpty() ? TEXT("pass 'landscape'") : *FString::Printf(TEXT("no '%s'"), *Name), *FString::Join(Labels, TEXT(", ")));
	return nullptr;
}

void FClaireonLandscapeText::CollectSplines(const ULandscapeInfo* Info, TArray<ULandscapeSplineControlPoint*>& OutPoints, TArray<ULandscapeSplineSegment*>& OutSegments)
{
	for (const TScriptInterface<ILandscapeSplineInterface>& Actor : Info->GetSplineActors())
	{
		if (ULandscapeSplinesComponent* Splines = Actor->GetSplinesComponent())
		{
			OutPoints.Append(Splines->GetControlPoints());
			OutSegments.Append(Splines->GetSegments());
		}
	}
}

FString FClaireonLandscapeText::Write(ULandscapeInfo* Info)
{
	const ALandscape* Landscape = Info->LandscapeActor.Get();
	FIntRect Extent;
	Info->GetLandscapeExtent(Extent);
	const FBox Bounds = Info->GetLoadedBounds();
	FString Out = FString::Printf(TEXT("# %s: %dx%d vertices, %d component(s) of %d quads, X %.0f..%.0f Y %.0f..%.0f Z %.0f..%.0f\n"), *Landscape->GetActorLabel(), Extent.Width() + 1, Extent.Height() + 1,
		Info->XYtoComponentMap.Num(), Info->ComponentSizeQuads, Bounds.Min.X, Bounds.Max.X, Bounds.Min.Y, Bounds.Max.Y, Bounds.Min.Z, Bounds.Max.Z);
	Out += Info->HasUnloadedComponentsInRegion(Extent.Min.X, Extent.Min.Y, Extent.Max.X, Extent.Max.Y) ? TEXT("# a part of it is not loaded\n") : TEXT("");
	for (const ULandscapeEditLayerBase* Layer : Landscape->GetEditLayersConst())
	{
		const bool bSplines = Layer->IsA<ULandscapeEditLayerSplines>();
		Out += FString::Printf(TEXT("edit layer %s%s%s%s\n"), *Layer->GetName().ToString(), bSplines ? TEXT(" = splines") : TEXT(""), Layer->IsVisible() ? TEXT("") : TEXT(" # hidden"), Layer->IsLocked() ? TEXT(" # locked") : TEXT(""));
	}
	for (const TPair<FName, FLandscapeTargetLayerSettings>& Layer : Landscape->GetTargetLayers())
	{
		Out += Layer.Value.LayerInfoObj ? FString::Printf(TEXT("layer %s = %s\n"), *Layer.Key.ToString(), *Layer.Value.LayerInfoObj->GetPathName()) : FString::Printf(TEXT("# layer %s has no layer info, 'layer %s' makes it\n"), *Layer.Key.ToString(), *Layer.Key.ToString());
	}
	Out += FClaireonPropertyText::Write(Landscape, FString(), { TEXT("TargetLayers"), TEXT("RootComponent") });

	TArray<ULandscapeSplineControlPoint*> Points;
	TArray<ULandscapeSplineSegment*> Segments;
	CollectSplines(Info, Points, Segments);
	for (int32 Index = 0; Index < Points.Num(); ++Index)
	{
		const FVector Place = Points[Index]->GetOuterULandscapeSplinesComponent()->GetComponentTransform().TransformPosition(Points[Index]->Location);
		Out += FClaireonPropertyText::ShortNumbers(FString::Printf(TEXT("point %d = (X=%f,Y=%f,Z=%f)\n"), Index, Place.X, Place.Y, Place.Z));
		Out += FClaireonPropertyText::Write(Points[Index], TEXT("    "), { TEXT("Location") });
	}
	for (int32 Index = 0; Index < Segments.Num(); ++Index)
	{
		Out += FString::Printf(TEXT("segment %d = %d -> %d\n"), Index, Points.IndexOfByKey(Segments[Index]->Connections[0].ControlPoint), Points.IndexOfByKey(Segments[Index]->Connections[1].ControlPoint));
		for (int32 End = 0; End < 2; ++End)
		{
			const FLandscapeSplineSegmentConnection& Connection = Segments[Index]->Connections[End];
			Out += FClaireonPropertyText::ShortNumbers(FString::Printf(TEXT("    Connections[%d].TangentLen = %f\n"), End, Connection.TangentLen));
			Out += Connection.SocketName.IsNone() ? FString() : FString::Printf(TEXT("    Connections[%d].SocketName = %s\n"), End, *Connection.SocketName.ToString());
		}
		Out += FClaireonPropertyText::Write(Segments[Index], TEXT("    "), { TEXT("Connections") });
	}
	return Out;
}

TArray<FString> FClaireonLandscapeText::Split(const FString& Line)
{
	TArray<FString> Out;
	int32 At = 0;
	while (At < Line.Len())
	{
		if (FChar::IsWhitespace(Line[At]))
		{
			++At;
			continue;
		}
		const TCHAR Close = Line[At] == TEXT('(') ? TEXT(')') : Line[At] == TEXT('"') ? TEXT('"') : TEXT(' ');
		int32 End = Line.Find(FString::Chr(Close), ESearchCase::CaseSensitive, ESearchDir::FromStart, At + 1);
		End = End == INDEX_NONE ? Line.Len() : End;
		Out.Add(Close == TEXT('"') ? Line.Mid(At + 1, End - At - 1) : Line.Mid(At, End - At + (Close == TEXT(')') ? 1 : 0)));
		At = End + 1;
	}
	return Out;
}

bool FClaireonLandscapeText::Take(TArray<FString>& Words, const TCHAR* Key, FString& Out)
{
	const int32 At = Words.IndexOfByKey(Key);
	if (!Words.IsValidIndex(At + 1) || At == INDEX_NONE)
	{
		return false;
	}
	Out = Words[At + 1];
	Words.RemoveAt(At, 2);
	return true;
}

bool FClaireonLandscapeText::TakeNumber(TArray<FString>& Words, const TCHAR* Key, double& Value, FString& OutError)
{
	FString Text;
	if (!Take(Words, Key, Text))
	{
		return true;
	}
	if (!Text.IsNumeric())
	{
		OutError = FString::Printf(TEXT("'%s %s' is not a number"), Key, *Text);
		return false;
	}
	Value = FCString::Atod(*Text);
	return true;
}

int32 FClaireonLandscapeText::ParseNumbers(const FString& Text, FVector& Out)
{
	TArray<FString> Parts;
	if (!Text.StartsWith(TEXT("(")) || !Text.EndsWith(TEXT(")")))
	{
		return 0;
	}
	Text.Mid(1, Text.Len() - 2).ParseIntoArray(Parts, TEXT(","));
	for (int32 Index = 0; Index < Parts.Num(); ++Index)
	{
		FString Number = Parts[Index].TrimStartAndEnd();
		Number.Split(TEXT("="), nullptr, &Number);
		if (Index > 2 || !Number.IsNumeric())
		{
			return 0;
		}
		Out[Index] = FCString::Atod(*Number);
	}
	return Parts.Num();
}

bool FClaireonLandscapeText::CheckNoWords(const TArray<FString>& Words, FString& OutError)
{
	if (!Words.IsEmpty())
	{
		OutError = FString::Printf(TEXT("'%s' is not expected here"), *FString::Join(Words, TEXT(" ")));
	}
	return Words.IsEmpty();
}

double FClaireonLandscapeText::Weight(const FArea& Area, const int32 X, const int32 Y)
{
	if (Area.Radius <= 0.0)
	{
		return 1.0;
	}
	const double Distance = FVector2D::Distance(FVector2D(Area.ToWorld.TransformPosition(FVector(X, Y, 0.0))), Area.Center) / Area.Radius;
	if (Distance > 1.0)
	{
		return 0.0;
	}
	return Area.Falloff <= 0.0 ? 1.0 : FMath::SmoothStep(0.0, 1.0, FMath::Min((1.0 - Distance) / Area.Falloff, 1.0));
}

void FClaireonLandscapeText::Blur(TArray<float>& Values, const int32 Width, const int32 Height, const int32 Size)
{
	TArray<double> Sums;
	for (const bool bRows : { true, false })
	{
		const int32 Length = bRows ? Width : Height;
		const int32 Step = bRows ? 1 : Width;
		Sums.SetNumZeroed(Length + 1);
		for (int32 Line = 0; Line < (bRows ? Height : Width); ++Line)
		{
			const int32 First = Line * (bRows ? Width : 1);
			for (int32 Index = 0; Index < Length; ++Index)
			{
				Sums[Index + 1] = Sums[Index] + Values[First + Index * Step];
			}
			for (int32 Index = 0; Index < Length; ++Index)
			{
				// The same count on both sides, so a slope stays as it is at the border
				const int32 Reach = FMath::Min3(Size, Index, Length - 1 - Index);
				Values[First + Index * Step] = static_cast<float>((Sums[Index + Reach + 1] - Sums[Index - Reach]) / (2 * Reach + 1));
			}
		}
	}
}

double FClaireonLandscapeText::RawHeight(const double WorldZ) const
{
	const FTransform ToWorld = Info->LandscapeActor->LandscapeActorToWorld();
	return LandscapeDataAccess::MidValue + (WorldZ - ToWorld.GetLocation().Z) / ToWorld.GetScale3D().Z * LANDSCAPE_INV_ZSCALE;
}

const ULandscapeEditLayerBase* FClaireonLandscapeText::GetEditLayer(const ELandscapeToolTargetType Type, FString& OutError) const
{
	const ALandscape* Landscape = Info->LandscapeActor.Get();
	const ULandscapeEditLayerBase* Layer = Landscape->GetEditLayerConst(EditLayer);
	for (const ULandscapeEditLayerBase* Other : EditLayer.IsValid() ? TArray<const ULandscapeEditLayerBase*>() : Landscape->GetEditLayersConst())
	{
		Layer = Layer || !Other->SupportsEditingTools() || Other->IsLocked() || !Other->IsVisible() ? Layer : Other;
	}
	if (!Layer)
	{
		OutError = TEXT("no edit layer can be sculpted, 'edit layer Name' makes one");
		return nullptr;
	}
	if (Layer->IsLocked() || !Layer->IsVisible() || !Layer->SupportsEditingTools() || !Layer->SupportsTargetType(Type) || Layer->GetAlphaForTargetType(Type) <= 0.0f)
	{
		OutError = FString::Printf(TEXT("edit layer %s is locked, hidden or cannot be sculpted"), *Layer->GetName().ToString());
		return nullptr;
	}
	return Layer;
}

ULandscapeLayerInfoObject* FClaireonLandscapeText::GetLayer(const FString& Name, FString& OutError) const
{
	const FLandscapeTargetLayerSettings* Layer = Info->LandscapeActor->GetTargetLayers().Find(FName(*Name));
	if (Layer && Layer->LayerInfoObj)
	{
		return Layer->LayerInfoObj;
	}
	TArray<FString> Names;
	for (const TPair<FName, FLandscapeTargetLayerSettings>& Other : Info->LandscapeActor->GetTargetLayers())
	{
		Names.Add(Other.Key.ToString());
	}
	OutError = FString::Printf(TEXT("no layer '%s' with a layer info, 'layer %s' makes one, layers: %s"), *Name, *Name, *FString::Join(Names, TEXT(", ")));
	return nullptr;
}

bool FClaireonLandscapeText::TakeArea(TArray<FString>& Words, FArea& Out, FString& OutError)
{
	Out.ToWorld = Info->LandscapeActor->LandscapeActorToWorld();
	FIntRect Extent;
	if (!Info->GetLandscapeExtent(Extent))
	{
		OutError = TEXT("no part of the landscape is loaded");
		return false;
	}
	Out.Rect = Extent;
	if (Words.RemoveSingle(TEXT("all")) == 0)
	{
		FVector Center = FVector::ZeroVector;
		const int32 At = Words.IndexOfByPredicate([](const FString& Word) { return Word.StartsWith(TEXT("(")); });
		if (At == INDEX_NONE || ParseNumbers(Words[At], Center) < 2)
		{
			OutError = TEXT("needs a place, '(1000, 2000) radius 500' or 'all'");
			return false;
		}
		Words.RemoveAt(At);
		Out.Center = FVector2D(Center);
		if (!TakeNumber(Words, TEXT("radius"), Out.Radius, OutError) || !TakeNumber(Words, TEXT("falloff"), Out.Falloff, OutError))
		{
			return false;
		}
		if (Out.Radius <= 0.0)
		{
			OutError = TEXT("needs 'radius' in world units");
			return false;
		}
		const FVector Local = Out.ToWorld.InverseTransformPosition(FVector(Out.Center, 0.0));
		const FVector Scale = Out.ToWorld.GetScale3D().GetAbs();
		Out.Rect.Min = FIntPoint(FMath::CeilToInt(Local.X - Out.Radius / Scale.X), FMath::CeilToInt(Local.Y - Out.Radius / Scale.Y)).ComponentMax(Extent.Min);
		Out.Rect.Max = FIntPoint(FMath::FloorToInt(Local.X + Out.Radius / Scale.X), FMath::FloorToInt(Local.Y + Out.Radius / Scale.Y)).ComponentMin(Extent.Max);
		if (Out.Rect.Min.X > Out.Rect.Max.X || Out.Rect.Min.Y > Out.Rect.Max.Y)
		{
			const FBox Bounds = Info->GetLoadedBounds();
			OutError = FString::Printf(TEXT("no vertex of the landscape is there, it has X %.0f..%.0f Y %.0f..%.0f, a vertex each %.0f"), Bounds.Min.X, Bounds.Max.X, Bounds.Min.Y, Bounds.Max.Y, Scale.X);
			return false;
		}
	}
	if (Info->HasUnloadedComponentsInRegion(Out.Rect.Min.X, Out.Rect.Min.Y, Out.Rect.Max.X, Out.Rect.Max.Y))
	{
		Notes = TEXT(", a part of the area is NOT loaded and stays as it was");
	}
	return true;
}

void FClaireonLandscapeText::Flush()
{
	if (Pending != 0)
	{
		Info->LandscapeActor->RequestLayersContentUpdate(static_cast<ELandscapeLayerUpdateMode>(Pending));
		Info->LandscapeActor->ForceUpdateLayersContent();
		Pending = 0;
	}
}

TArray<float> FClaireonLandscapeText::ReadGround(const FIntRect& Rect)
{
	Flush();
	TArray<uint16> Raw;
	Raw.Init(static_cast<uint16>(LandscapeDataAccess::MidValue), (Rect.Width() + 1) * (Rect.Height() + 1));
	FLandscapeEditDataInterface Edit(Info, FGuid());
	Edit.SetShouldDirtyPackage(false);
	Edit.GetHeightDataFast(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Raw.GetData(), 0);
	return TArray<float>(Raw);
}

void FClaireonLandscapeText::WriteGround(const FIntRect& Rect, const TArray<float>& Ground, const TArray<float>& Target, const ULandscapeEditLayerBase* Layer)
{
	TArray<uint16> Raw;
	Raw.Init(static_cast<uint16>(LandscapeDataAccess::MidValue), Ground.Num());
	FLandscapeEditDataInterface Edit(Info, Layer->GetGuid());
	Edit.GetHeightDataFast(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Raw.GetData(), 0);
	const float Alpha = Layer->GetAlphaForTargetType(ELandscapeToolTargetType::Heightmap);
	for (int32 Index = 0; Index < Raw.Num(); ++Index)
	{
		Raw[Index] = static_cast<uint16>(FMath::Clamp(FMath::RoundToInt(Raw[Index] + (Target[Index] - Ground[Index]) / Alpha), 0, 65535));
	}
	Edit.SetHeightData(Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Raw.GetData(), 0, true);
	Pending |= ELandscapeLayerUpdateMode::Update_Heightmap_All;
}

TArray<uint8> FClaireonLandscapeText::ReadWeights(const FIntRect& Rect, ULandscapeLayerInfoObject* Layer, const FGuid& InEditLayer) const
{
	TArray<uint8> Weights;
	Weights.SetNumZeroed((Rect.Width() + 1) * (Rect.Height() + 1));
	FLandscapeEditDataInterface Edit(Info, InEditLayer);
	Edit.GetWeightDataFast(Layer, Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Weights.GetData(), 0);
	return Weights;
}

void FClaireonLandscapeText::WriteWeights(const FIntRect& Rect, ULandscapeLayerInfoObject* Layer, const FGuid& InEditLayer, const TArray<uint8>& Weights)
{
	FLandscapeEditDataInterface Edit(Info, InEditLayer);
	Edit.SetAlphaData(Layer, Rect.Min.X, Rect.Min.Y, Rect.Max.X, Rect.Max.Y, Weights.GetData(), 0);
	Pending |= ELandscapeLayerUpdateMode::Update_Weightmap_All;
}

bool FClaireonLandscapeText::Create(TArray<FString>& Words, FString& OutError)
{
	FVector Center = FVector::ZeroVector;
	FVector Scale(100.0);
	FString Text;
	FString File;
	const FString Label = !Words.IsEmpty() && Words[0] != TEXT("size") && Words[0] != TEXT("from") ? Words[0] : FString();
	Words.RemoveAt(0, Label.IsEmpty() ? 0 : 1);
	if (Take(Words, TEXT("at"), Text) && ParseNumbers(Text, Center) != 3)
	{
		OutError = FString::Printf(TEXT("'at %s' is not '(X, Y, Z)'"), *Text);
		return false;
	}
	if (Take(Words, TEXT("scale"), Text) && (ParseNumbers(Text, Scale) != 3 || Scale.GetMin() <= 0.0))
	{
		OutError = FString::Printf(TEXT("'scale %s' is not '(100, 100, 100)'"), *Text);
		return false;
	}
	FIntPoint Size(505, 505);
	TArray<uint16> Heights;
	FLandscapeImportDescriptor Descriptor;
	FText Message;
	if (Take(Words, TEXT("size"), Text))
	{
		FString X = Text;
		FString Y = Text;
		Text.Split(TEXT("x"), &X, &Y);
		Size = FIntPoint(FCString::Atoi(*X), FCString::Atoi(*Y));
	}
	if (Take(Words, TEXT("from"), File))
	{
		if (FLandscapeImportHelper::GetHeightmapImportDescriptor(File, true, false, Descriptor, Message) == ELandscapeImportResult::Error || Descriptor.ImportResolutions.IsEmpty()
			|| FLandscapeImportHelper::GetHeightmapImportData(Descriptor, 0, Heights, Message) == ELandscapeImportResult::Error)
		{
			OutError = FString::Printf(TEXT("cannot read '%s': %s"), *File, *Message.ToString());
			return false;
		}
		Size = FIntPoint(Descriptor.ImportResolutions[0].Width, Descriptor.ImportResolutions[0].Height);
	}
	if (Size.GetMin() < 8 || Size.GetMax() > 8161)
	{
		OutError = TEXT("size is the count of vertices on a side, 8 to 8161");
		return false;
	}
	int32 Quads = 63;
	int32 Sections = 1;
	FIntPoint Components(0, 0);
	if (Take(Words, TEXT("section"), Text))
	{
		FString Left = Text;
		FString Right = TEXT("1");
		Text.Split(TEXT("x"), &Left, &Right);
		Quads = FCString::Atoi(*Left);
		Sections = FCString::Atoi(*Right);
		if (Quads < 7 || Quads > 255 || !FMath::IsPowerOfTwo(Quads + 1) || (Sections != 1 && Sections != 2))
		{
			OutError = TEXT("section is 7, 15, 31, 63, 127 or 255 quads, 'x1' or 'x2'");
			return false;
		}
		Components = FIntPoint(FMath::DivideAndRoundUp(Size.X - 1, Quads * Sections), FMath::DivideAndRoundUp(Size.Y - 1, Quads * Sections));
	}
	else
	{
		FLandscapeImportHelper::ChooseBestComponentSizeForImport(Size.X, Size.Y, Quads, Sections, Components);
	}
	if (!CheckNoWords(Words, OutError))
	{
		return false;
	}
	const FIntPoint Real = Components * Quads * Sections + FIntPoint(1, 1);
	if (Heights.IsEmpty())
	{
		Heights.Init(static_cast<uint16>(LandscapeDataAccess::MidValue), Real.X * Real.Y);
	}
	else if (Real != Size)
	{
		TArray<uint16> Fitted;
		FLandscapeImportHelper::TransformHeightmapImportData(Heights, Fitted, Descriptor.ImportResolutions[0], FLandscapeImportResolution(Real.X, Real.Y), ELandscapeImportTransformType::Resample);
		Heights = MoveTemp(Fitted);
	}
	Notes += Real == Size ? FString() : FString::Printf(TEXT(", size is %dx%d to fit whole components"), Real.X, Real.Y);

	FActorSpawnParameters Parameters;
	Parameters.ObjectFlags |= RF_Transactional;
	ALandscape* Landscape = World->SpawnActor<ALandscape>(Center - FVector((Real.X - 1) * Scale.X, (Real.Y - 1) * Scale.Y, 0.0) / 2.0, FRotator::ZeroRotator, Parameters);
	Landscape->SetActorRelativeScale3D(Scale);
	// The same steps for the lighting as in the landscape mode
	Landscape->StaticLightingLOD = FMath::DivideAndRoundUp(FMath::CeilLogTwo((Real.X * Real.Y) / (2048 * 2048) + 1), 2u);
	Landscape->Import(FGuid::NewGuid(), 0, 0, Real.X - 1, Real.Y - 1, Sections, Quads, { { FGuid(), MoveTemp(Heights) } }, *File,
		{ { FGuid(), TArray<FLandscapeImportLayerInfo>() } }, ELandscapeImportAlphamapType::Additive, TArrayView<const FLandscapeLayer>());
	Info = Landscape->GetLandscapeInfo();
	FActorLabelUtilities::SetActorLabelUnique(Landscape, Label.IsEmpty() ? TEXT("Landscape") : Label);
	Info->UpdateLayerInfoMap(Landscape);
	ULandscapeSubsystem* Subsystem = World->GetSubsystem<ULandscapeSubsystem>();
	if (Subsystem && Subsystem->IsGridBased())
	{
		Subsystem->ChangeGridSize(Info, 2);
	}
	EditLayer.Invalidate();
	Pending |= ELandscapeLayerUpdateMode::Update_All;
	return true;
}

bool FClaireonLandscapeText::RunBrush(const FString& Action, TArray<FString>& Words, FString& OutError)
{
	const bool bPaint = Action == TEXT("paint") || Action == TEXT("erase");
	const bool bHole = Action == TEXT("hole") || Action == TEXT("fill");
	const FString LayerName = bPaint && !Words.IsEmpty() ? Words[0] : FString();
	Words.RemoveAt(0, LayerName.IsEmpty() ? 0 : 1);
	FArea Area;
	double Strength = 1.0;
	if (!TakeArea(Words, Area, OutError) || !TakeNumber(Words, TEXT("strength"), Strength, OutError))
	{
		return false;
	}
	const int32 Width = Area.Rect.Width() + 1;
	if (bPaint || bHole)
	{
		const ULandscapeEditLayerBase* Layer = GetEditLayer(bHole ? ELandscapeToolTargetType::Visibility : ELandscapeToolTargetType::Weightmap, OutError);
		ULandscapeLayerInfoObject* Target = !Layer ? nullptr : bHole ? ALandscapeProxy::VisibilityLayer : GetLayer(LayerName, OutError);
		if (!Target || !CheckNoWords(Words, OutError))
		{
			return false;
		}
		// A hole has no soft border
		Area.Falloff = bHole ? 0.0 : Area.Falloff;
		const bool bAdd = Action == TEXT("paint") || Action == TEXT("hole");
		TArray<uint8> Weights = ReadWeights(Area.Rect, Target, Layer->GetGuid());
		for (int32 Index = 0; Index < Weights.Num(); ++Index)
		{
			const int32 Value = FMath::RoundToInt(255.0 * FMath::Clamp(Strength, 0.0, 1.0) * Weight(Area, Area.Rect.Min.X + Index % Width, Area.Rect.Min.Y + Index / Width));
			Weights[Index] = static_cast<uint8>(bAdd ? FMath::Max<int32>(Weights[Index], Value) : FMath::Min<int32>(Weights[Index], 255 - Value));
		}
		WriteWeights(Area.Rect, Target, Layer->GetGuid(), Weights);
		// The engine drops them without a word
		if (Action == TEXT("hole") && ReadWeights(Area.Rect, Target, Layer->GetGuid()) != Weights)
		{
			OutError = TEXT("holes need a material with a LandscapeVisibilityMask node in LandscapeMaterial or LandscapeHoleMaterial");
			return false;
		}
		return true;
	}

	const ULandscapeEditLayerBase* Layer = GetEditLayer(ELandscapeToolTargetType::Heightmap, OutError);
	double By = 0.0;
	if (!Layer || !TakeNumber(Words, TEXT("by"), By, OutError))
	{
		return false;
	}
	const FTransform ToWorld = Info->LandscapeActor->LandscapeActorToWorld();
	const bool bMove = Action == TEXT("raise") || Action == TEXT("lower");
	if (bMove && By <= 0.0)
	{
		OutError = FString::Printf(TEXT("%s needs 'by' in world units, more than 0"), *Action);
		return false;
	}
	const TArray<float> Ground = ReadGround(Area.Rect);
	TArray<float> Target = Ground;
	if (bMove)
	{
		const double Raw = By / ToWorld.GetScale3D().Z * LANDSCAPE_INV_ZSCALE * (Action == TEXT("raise") ? 1.0 : -1.0);
		for (float& Value : Target)
		{
			Value += Raw;
		}
	}
	else if (Action == TEXT("flatten"))
	{
		// Without a height it is the one in the middle
		double To = ToWorld.GetLocation().Z + (Ground[Ground.Num() / 2] - LandscapeDataAccess::MidValue) * LANDSCAPE_ZSCALE * ToWorld.GetScale3D().Z;
		if (!TakeNumber(Words, TEXT("to"), To, OutError))
		{
			return false;
		}
		Target.Init(static_cast<float>(RawHeight(To)), Ground.Num());
	}
	else
	{
		// The brush needs what is around of it too
		const int32 Size = Area.Radius > 0.0 ? FMath::Clamp(Width / 8, 1, 32) : 2;
		FIntRect Extent;
		Info->GetLandscapeExtent(Extent);
		const FIntRect Wide(FIntPoint(Area.Rect.Min - FIntPoint(Size, Size)).ComponentMax(Extent.Min), FIntPoint(Area.Rect.Max + FIntPoint(Size, Size)).ComponentMin(Extent.Max));
		TArray<float> Around = ReadGround(Wide);
		Blur(Around, Wide.Width() + 1, Wide.Height() + 1, Size);
		for (int32 Index = 0; Index < Target.Num(); ++Index)
		{
			const FIntPoint At = Area.Rect.Min + FIntPoint(Index % Width, Index / Width) - Wide.Min;
			Target[Index] = Around[At.Y * (Wide.Width() + 1) + At.X];
		}
	}
	if (!CheckNoWords(Words, OutError))
	{
		return false;
	}
	for (int32 Index = 0; Index < Target.Num(); ++Index)
	{
		Target[Index] = FMath::Lerp(Ground[Index], Target[Index], Strength * Weight(Area, Area.Rect.Min.X + Index % Width, Area.Rect.Min.Y + Index / Width));
	}
	WriteGround(Area.Rect, Ground, Target, Layer);
	return true;
}

bool FClaireonLandscapeText::RunImport(TArray<FString>& Words, FString& OutError)
{
	FIntRect Extent;
	if (Words.Num() != 2 || !Info->GetLandscapeExtent(Extent))
	{
		OutError = TEXT("is not 'import height \"C:/File.png\"' or 'import LayerName \"C:/File.png\"'");
		return false;
	}
	const FLandscapeImportResolution Size(Extent.Width() + 1, Extent.Height() + 1);
	const bool bHeight = Words[0] == TEXT("height");
	const ULandscapeEditLayerBase* Layer = GetEditLayer(bHeight ? ELandscapeToolTargetType::Heightmap : ELandscapeToolTargetType::Weightmap, OutError);
	ULandscapeLayerInfoObject* Target = !Layer || bHeight ? nullptr : GetLayer(Words[0], OutError);
	if (!Layer || (!bHeight && !Target))
	{
		return false;
	}
	FLandscapeImportDescriptor Descriptor;
	FText Message;
	TArray<uint16> Heights;
	TArray<uint8> Weights;
	const FName Name(*Words[0]);
	ELandscapeImportResult Result = bHeight ? FLandscapeImportHelper::GetHeightmapImportDescriptor(Words[1], true, false, Descriptor, Message)
		: FLandscapeImportHelper::GetWeightmapImportDescriptor(Words[1], true, false, Name, Descriptor, Message);
	if (Result != ELandscapeImportResult::Error && !Descriptor.ImportResolutions.IsEmpty())
	{
		Result = bHeight ? FLandscapeImportHelper::GetHeightmapImportData(Descriptor, 0, Heights, Message) : FLandscapeImportHelper::GetWeightmapImportData(Descriptor, 0, Name, Weights, Message);
	}
	if (Result == ELandscapeImportResult::Error || Descriptor.ImportResolutions.IsEmpty())
	{
		OutError = FString::Printf(TEXT("cannot read '%s': %s"), *Words[1], *Message.ToString());
		return false;
	}
	const FLandscapeImportResolution FileSize = Descriptor.ImportResolutions[0];
	Notes += FileSize == Size ? FString() : FString::Printf(TEXT(", %s was stretched from %dx%d"), *FPaths::GetCleanFilename(Words[1]), FileSize.Width, FileSize.Height);
	if (bHeight)
	{
		TArray<uint16> Fitted;
		FLandscapeImportHelper::TransformHeightmapImportData(Heights, Fitted, FileSize, Size, ELandscapeImportTransformType::Resample);
		const TArray<float> Ground = ReadGround(Extent);
		WriteGround(Extent, Ground, TArray<float>(Fitted), Layer);
		return true;
	}
	TArray<uint8> Fitted;
	FLandscapeImportHelper::TransformWeightmapImportData(Weights, Fitted, FileSize, Size, ELandscapeImportTransformType::Resample);
	WriteWeights(Extent, Target, Layer->GetGuid(), Fitted);
	return true;
}

bool FClaireonLandscapeText::RunEditLayer(const FString& Name, const FString& Kind, FString& OutError)
{
	ALandscape* Landscape = Info->LandscapeActor.Get();
	const ULandscapeEditLayerBase* Layer = Landscape->GetEditLayerConst(FName(*Name));
	const bool bSplines = Kind == TEXT("splines");
	if (!Kind.IsEmpty() && !bSplines)
	{
		OutError = FString::Printf(TEXT("'%s' is not a kind of edit layer, there is 'splines'"), *Kind);
		return false;
	}
	if (!Layer)
	{
		if (bSplines && Landscape->FindEditLayerOfTypeConst(ULandscapeEditLayerSplines::StaticClass()))
		{
			OutError = TEXT("the landscape has an edit layer for splines already");
			return false;
		}
		Layer = Landscape->GetEditLayerConst(Landscape->CreateLayer(FName(*Name), bSplines ? ULandscapeEditLayerSplines::StaticClass() : ULandscapeEditLayer::StaticClass()));
		if (!Layer)
		{
			OutError = TEXT("the landscape cannot have more edit layers");
			return false;
		}
		Pending |= ELandscapeLayerUpdateMode::Update_All;
	}
	if (Layer->SupportsEditingTools())
	{
		EditLayer = Layer->GetGuid();
	}
	return true;
}

bool FClaireonLandscapeText::RunLayer(const FString& Name, const FString& Path, FString& OutError)
{
	ALandscape* Landscape = Info->LandscapeActor.Get();
	const FName LayerName(*Name);
	const FLandscapeTargetLayerSettings* Now = Landscape->GetTargetLayers().Find(LayerName);
	if (Name.Contains(TEXT(" ")) || (Path.IsEmpty() && Now && Now->LayerInfoObj))
	{
		OutError = Name.Contains(TEXT(" ")) ? FString::Printf(TEXT("'%s' has a space"), *Name) : FString();
		return OutError.IsEmpty();
	}
	ULandscapeLayerInfoObject* Layer = Path.IsEmpty() ? nullptr : LoadObject<ULandscapeLayerInfoObject>(nullptr, *Path, nullptr, LOAD_NoWarn | LOAD_Quiet);
	if (!Layer)
	{
		const FString Package = FPackageName::ObjectPathToPackageName(Path);
		if (Path.IsEmpty() && !FPackageName::DoesPackageExist(Landscape->GetLevel()->GetPackage()->GetName()))
		{
			OutError = FString::Printf(TEXT("the level is not saved yet, give the place: 'layer %s = /Game/Folder/%s_LayerInfo'"), *Name, *Name);
			return false;
		}
		if (!Path.IsEmpty() && (!FPackageName::IsValidLongPackageName(Package) || FPackageName::DoesPackageExist(Package)))
		{
			OutError = FString::Printf(TEXT("'%s' is not a layer info or a place for a new one"), *Path);
			return false;
		}
		Layer = Path.IsEmpty() ? UE::Landscape::CreateTargetLayerInfo(LayerName, UE::Landscape::GetSharedAssetsPath(Landscape->GetLevel()))
			: UE::Landscape::CreateTargetLayerInfo(LayerName, FPackageName::GetLongPackagePath(Package), FPackageName::GetShortName(Package));
		if (!Layer)
		{
			OutError = FString::Printf(TEXT("could not make a layer info for %s"), *Name);
			return false;
		}
		Made.Add(Layer);
		Notes += FString::Printf(TEXT(", made %s"), *Layer->GetPathName());
	}
	if (Layer->GetLayerName() != LayerName)
	{
		OutError = FString::Printf(TEXT("%s is for the layer %s"), *Layer->GetName(), *Layer->GetLayerName().ToString());
		return false;
	}
	Landscape->Modify();
	if (Now)
	{
		Landscape->UpdateTargetLayer(LayerName, FLandscapeTargetLayerSettings(Layer));
	}
	else
	{
		Landscape->AddTargetLayer(LayerName, FLandscapeTargetLayerSettings(Layer));
	}
	Info->UpdateLayerInfoMap(Landscape);
	return true;
}

ULandscapeSplinesComponent* FClaireonLandscapeText::GetSplines()
{
	for (const TScriptInterface<ILandscapeSplineInterface>& Actor : Info->GetSplineActors())
	{
		if (ULandscapeSplinesComponent* Splines = Actor->GetSplinesComponent())
		{
			return Splines;
		}
	}
	ALandscape* Landscape = Info->LandscapeActor.Get();
	if (World->IsPartitionedWorld())
	{
		return Info->CreateSplineActor(Landscape->GetActorLocation())->GetSplinesComponent();
	}
	Landscape->CreateSplineComponent();
	return Landscape->GetSplinesComponent();
}

bool FClaireonLandscapeText::RunPoint(const FString& Index, const FString& Value, FString& OutError)
{
	TArray<ULandscapeSplineControlPoint*> Points;
	TArray<ULandscapeSplineSegment*> Segments;
	CollectSplines(Info, Points, Segments);
	const int32 At = Index.IsEmpty() ? Points.Num() : FCString::Atoi(*Index);
	FVector Place = FVector::ZeroVector;
	const int32 Count = ParseNumbers(Value, Place);
	if ((!Index.IsEmpty() && !Index.IsNumeric()) || At < 0 || At > Points.Num() || (Count < 2 && !(Value.IsEmpty() && Points.IsValidIndex(At))))
	{
		OutError = FString::Printf(TEXT("is not 'point %d = (X, Y, Z)', Z can be left out to take the ground"), Points.Num());
		return false;
	}
	ULandscapeSplineControlPoint* Point = Points.IsValidIndex(At) ? Points[At] : nullptr;
	if (!Point)
	{
		ULandscapeSplinesComponent* Splines = GetSplines();
		Splines->Modify();
		Point = NewObject<ULandscapeSplineControlPoint>(Splines, NAME_None, RF_Transactional);
		Splines->GetControlPoints().Add(Point);
	}
	Point->Modify();
	const FTransform ToWorld = Info->LandscapeActor->LandscapeActorToWorld();
	const FVector Local = ToWorld.InverseTransformPosition(Place);
	if (Count == 2)
	{
		FIntRect Extent;
		Info->GetLandscapeExtent(Extent);
		const FIntPoint Vertex(FMath::Clamp(FMath::RoundToInt(Local.X), Extent.Min.X, Extent.Max.X), FMath::Clamp(FMath::RoundToInt(Local.Y), Extent.Min.Y, Extent.Max.Y));
		Place.Z = ToWorld.GetLocation().Z + (ReadGround(FIntRect(Vertex, Vertex))[0] - LandscapeDataAccess::MidValue) * LANDSCAPE_ZSCALE * ToWorld.GetScale3D().Z;
	}
	if (Count > 0)
	{
		// The engine leaves a slot in the ground where two segments meet right on a line of vertices
		for (int32 Axis = 0; Axis < 2; ++Axis)
		{
			Place[Axis] += FMath::IsNearlyEqual(Local[Axis], FMath::RoundToDouble(Local[Axis]), 0.0005) ? 0.001 * ToWorld.GetScale3D()[Axis] : 0.0;
		}
		Point->Location = Point->GetOuterULandscapeSplinesComponent()->GetComponentTransform().InverseTransformPosition(Place);
	}
	ChangedPoints.Add(Point);
	Block = Point;
	return true;
}

bool FClaireonLandscapeText::RunSegment(const FString& Index, const FString& Value, FString& OutError)
{
	TArray<ULandscapeSplineControlPoint*> Points;
	TArray<ULandscapeSplineSegment*> Segments;
	CollectSplines(Info, Points, Segments);
	const int32 At = Index.IsEmpty() ? Segments.Num() : FCString::Atoi(*Index);
	FString From;
	FString To;
	const bool bEnds = Value.Split(TEXT("->"), &From, &To) && From.TrimStartAndEnd().IsNumeric() && To.TrimStartAndEnd().IsNumeric();
	ULandscapeSplineControlPoint* Start = bEnds && Points.IsValidIndex(FCString::Atoi(*From)) ? Points[FCString::Atoi(*From)] : nullptr;
	ULandscapeSplineControlPoint* End = bEnds && Points.IsValidIndex(FCString::Atoi(*To)) ? Points[FCString::Atoi(*To)] : nullptr;
	ULandscapeSplineSegment* Segment = Segments.IsValidIndex(At) ? Segments[At] : nullptr;
	if ((!Index.IsEmpty() && !Index.IsNumeric()) || At < 0 || At > Segments.Num() || (!Segment && (!Start || !End)) || (!Value.IsEmpty() && !bEnds))
	{
		OutError = FString::Printf(TEXT("is not 'segment %d = 0 -> 1' with two of the %d point(s)"), Segments.Num(), Points.Num());
		return false;
	}
	if (Segment)
	{
		if (bEnds && (Segment->Connections[0].ControlPoint != Start || Segment->Connections[1].ControlPoint != End))
		{
			OutError = FString::Printf(TEXT("segment %d has other ends, delete it and add a new one"), At);
			return false;
		}
		Segment->Modify();
		ChangedSegments.Add(Segment);
		Block = Segment;
		return true;
	}
	const bool bJoined = Start->ConnectedSegments.ContainsByPredicate([End](const FLandscapeSplineConnection& Connection) { return Connection.GetFarConnection().ControlPoint == End; });
	if (Start == End || bJoined || Start->GetOuter() != End->GetOuter())
	{
		OutError = Start == End ? TEXT("a segment needs two points") : bJoined ? TEXT("these points have a segment already") : TEXT("the points are in different spline actors");
		return false;
	}
	ULandscapeSplinesComponent* Splines = Start->GetOuterULandscapeSplinesComponent();
	Splines->Modify();
	Start->Modify();
	End->Modify();
	Segment = NewObject<ULandscapeSplineSegment>(Splines, NAME_None, RF_Transactional);
	Splines->GetSegments().Add(Segment);
	Segment->Connections[0].ControlPoint = Start;
	Segment->Connections[1].ControlPoint = End;
	Segment->Connections[0].SocketName = Start->GetBestConnectionTo(End->Location);
	Segment->Connections[1].SocketName = End->GetBestConnectionTo(Start->Location);
	Segment->Connections[0].TangentLen = static_cast<float>(FVector::Distance(Start->Location, End->Location));
	Segment->Connections[1].TangentLen = Segment->Connections[0].TangentLen;
	Start->ConnectedSegments.Add(FLandscapeSplineConnection(Segment, 0));
	End->ConnectedSegments.Add(FLandscapeSplineConnection(Segment, 1));
	for (ULandscapeSplineControlPoint* Point : { Start, End })
	{
		if (!Rotated.Contains(Point))
		{
			Point->AutoCalcRotation(true);
		}
		ChangedPoints.Add(Point);
	}
	Segment->AutoFlipTangents();
	ChangedSegments.Add(Segment);
	Block = Segment;
	return true;
}

void FClaireonLandscapeText::DeleteSegment(ULandscapeSplineSegment* Segment)
{
	ULandscapeSplinesComponent* Splines = Segment->GetOuterULandscapeSplinesComponent();
	Splines->Modify();
	Segment->Modify();
	for (int32 End = 0; End < 2; ++End)
	{
		ULandscapeSplineControlPoint* Point = Segment->Connections[End].ControlPoint;
		Point->Modify();
		Point->ConnectedSegments.Remove(FLandscapeSplineConnection(Segment, End));
		ChangedPoints.Add(Point);
	}
	Segment->DeleteSplinePoints();
	Splines->GetSegments().Remove(Segment);
	ChangedSegments.Remove(Segment);
}

bool FClaireonLandscapeText::Delete(const TArray<FString>& Words, FString& OutError)
{
	ALandscape* Landscape = Info->LandscapeActor.Get();
	TArray<ULandscapeSplineControlPoint*> Points;
	TArray<ULandscapeSplineSegment*> Segments;
	CollectSplines(Info, Points, Segments);
	const FString Name = Words.IsEmpty() ? FString() : Words.Last();
	const int32 Index = Name.IsNumeric() ? FCString::Atoi(*Name) : INDEX_NONE;
	if (Words.Num() == 3 && Words[0] == TEXT("edit") && Words[1] == TEXT("layer"))
	{
		const int32 At = Landscape->GetLayerIndex(FName(*Name));
		if (At == INDEX_NONE || Landscape->GetLayerCount() < 2 || !Landscape->DeleteLayer(At))
		{
			OutError = FString::Printf(TEXT("edit layer '%s' is not there, or it is the last one or locked"), *Name);
			return false;
		}
		EditLayer.Invalidate();
		Pending |= ELandscapeLayerUpdateMode::Update_All;
		return true;
	}
	if (Words.Num() == 2 && Words[0] == TEXT("layer") && Landscape->HasTargetLayer(FName(*Name)))
	{
		Info->DeleteLayer(Landscape->GetTargetLayers().Find(FName(*Name))->LayerInfoObj, FName(*Name));
		Pending |= ELandscapeLayerUpdateMode::Update_Weightmap_All;
		return true;
	}
	if (Words.Num() == 2 && Words[0] == TEXT("segment") && Segments.IsValidIndex(Index))
	{
		DeleteSegment(Segments[Index]);
		return true;
	}
	if (Words.Num() == 2 && Words[0] == TEXT("point") && Points.IsValidIndex(Index))
	{
		ULandscapeSplineControlPoint* Point = Points[Index];
		while (!Point->ConnectedSegments.IsEmpty())
		{
			DeleteSegment(Point->ConnectedSegments.Last().Segment);
		}
		ULandscapeSplinesComponent* Splines = Point->GetOuterULandscapeSplinesComponent();
		Splines->Modify();
		Point->Modify();
		Point->DeleteSplinePoints();
		Splines->GetControlPoints().Remove(Point);
		ChangedPoints.Remove(Point);
		Splines->MarkRenderStateDirty();
		return true;
	}
	OutError = FString::Printf(TEXT("nothing to delete, there are %d point(s) and %d segment(s), 'del layer Name' and 'del edit layer Name' take names"), Points.Num(), Segments.Num());
	return false;
}

void FClaireonLandscapeText::UpdateSplines()
{
	for (ULandscapeSplineControlPoint* Point : ChangedPoints)
	{
		Point->UpdateSplinePoints();
	}
	for (ULandscapeSplineSegment* Segment : ChangedSegments)
	{
		Segment->UpdateSplinePoints();
	}
	if (!ChangedPoints.IsEmpty() || !ChangedSegments.IsEmpty())
	{
		// An edit layer for splines takes them into the ground
		Info->RequestSplineLayerUpdate();
	}
	ChangedPoints.Reset();
	ChangedSegments.Reset();
}

bool FClaireonLandscapeText::RunLine(const FString& Line, FString& OutError)
{
	if (FChar::IsWhitespace(Line[0]) && Block)
	{
		const FString Property = Line.TrimStart();
		if (Property.StartsWith(TEXT("Rotation")))
		{
			Rotated.Add(Block);
		}
		return FClaireonPropertyText::Apply(Block, Property, OutError);
	}
	Block = nullptr;
	FString Left = Line.TrimStartAndEnd();
	FString Value;
	TArray<FString> Words = Split(Left);
	const FString Action = Words[0];
	Words.RemoveAt(0);
	if (Action == TEXT("create"))
	{
		return Create(Words, OutError);
	}
	if (!Info || !Info->LandscapeActor.IsValid())
	{
		OutError = TEXT("the main landscape actor is not loaded");
		return false;
	}
	if (Action == TEXT("raise") || Action == TEXT("lower") || Action == TEXT("flatten") || Action == TEXT("smooth") || Action == TEXT("paint") || Action == TEXT("erase") || Action == TEXT("hole") || Action == TEXT("fill"))
	{
		return RunBrush(Action, Words, OutError);
	}
	if (Action == TEXT("import"))
	{
		return RunImport(Words, OutError);
	}
	if (Action == TEXT("del"))
	{
		return Delete(Words, OutError);
	}
	if (Left == TEXT("apply splines"))
	{
		const ULandscapeEditLayerBase* Layer = GetEditLayer(ELandscapeToolTargetType::Heightmap, OutError);
		if (!Layer)
		{
			return false;
		}
		UpdateSplines();
		const FScopedSetLandscapeEditingLayer Scope(Info->LandscapeActor.Get(), Layer->GetGuid());
		if (!Info->ApplySplines())
		{
			OutError = TEXT("no spline changes the ground");
			return false;
		}
		Pending |= ELandscapeLayerUpdateMode::Update_All;
		return true;
	}
	Left.Split(TEXT("="), &Left, &Value);
	Left.TrimStartAndEndInline();
	Value.TrimStartAndEndInline();
	if (Left.StartsWith(TEXT("edit layer ")))
	{
		return RunEditLayer(Left.Mid(11).TrimStart(), Value, OutError);
	}
	if (Left.StartsWith(TEXT("layer ")))
	{
		return RunLayer(Left.Mid(6).TrimStart(), Value, OutError);
	}
	if (Action == TEXT("point"))
	{
		return RunPoint(Left.Mid(5).TrimStart(), Value, OutError);
	}
	if (Action == TEXT("segment"))
	{
		return RunSegment(Left.Mid(7).TrimStart(), Value, OutError);
	}
	if (!FClaireonPropertyText::IsAssignment(Line))
	{
		OutError = FString::Printf(TEXT("'%s' is not raise, lower, flatten, smooth, paint, erase, hole, fill, import, layer, edit layer, point, segment, apply splines, del or 'Name = value'"), *Line.TrimStartAndEnd());
		return false;
	}
	return FClaireonPropertyText::Apply(Info->LandscapeActor.Get(), Line.TrimStart(), OutError);
}

bool FClaireonLandscapeText::Run(const FString& Script, FString& OutError)
{
	TArray<FString> Lines;
	Script.ParseIntoArrayLines(Lines, false);
	for (int32 Index = 0; Index < Lines.Num(); ++Index)
	{
		const FString Line = FClaireonPropertyText::CleanLine(Lines[Index]);
		if (!Line.TrimStart().IsEmpty() && !RunLine(Line, OutError))
		{
			OutError = FString::Printf(TEXT("script line %d: %s"), Index + 1, *OutError);
			return false;
		}
	}
	UpdateSplines();
	Flush();
	return true;
}

void FClaireonLandscapeText::Discard()
{
	for (UObject* Asset : Made)
	{
		FAssetRegistryModule::AssetDeleted(Asset);
		Asset->ClearFlags(RF_Public | RF_Standalone);
		Asset->Rename(nullptr, GetTransientPackage(), REN_DontCreateRedirectors | REN_NonTransactional);
		Asset->MarkAsGarbage();
	}
	if (IsValid(Info) && Info->LandscapeActor.IsValid())
	{
		Info->UpdateLayerInfoMap(Info->LandscapeActor.Get());
		Pending = ELandscapeLayerUpdateMode::Update_All;
		Flush();
	}
}

bool FClaireonLandscapeText::Save(FString& OutError)
{
	TMap<UPackage*, UObject*> Packages;
	const auto Add = [&Packages, this](UObject* Object)
	{
		UPackage* Package = Object->GetPackage();
		if (Package->IsDirty())
		{
			Packages.Add(Package, Package->ContainsMap() ? World : Object);
		}
	};
	Info->ForEachLandscapeProxy([&Add](ALandscapeProxy* Proxy)
	{
		Add(Proxy);
		return true;
	});
	for (const TScriptInterface<ILandscapeSplineInterface>& Actor : Info->GetSplineActors())
	{
		Add(Actor.GetObject());
	}
	for (UObject* Asset : Made)
	{
		Add(Asset);
	}
	for (const TPair<UPackage*, UObject*>& Package : Packages)
	{
		if (!ClaireonAssetUtils::SaveAsset(Package.Value, OutError))
		{
			return false;
		}
	}
	return true;
}
