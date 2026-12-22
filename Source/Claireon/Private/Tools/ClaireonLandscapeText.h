// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "CoreMinimal.h"
#include "LandscapeComponent.h"
#include "LandscapeEditTypes.h"

class ALandscape;
class ULandscapeEditLayerBase;
class ULandscapeInfo;
class ULandscapeLayerInfoObject;
class ULandscapeSplineControlPoint;
class ULandscapeSplineSegment;
class ULandscapeSplinesComponent;

/** Landscape of a level as text, and a script that sculpts, paints and lays splines */
class FClaireonLandscapeText
{
public:
	/** The landscape with the label or name, the only one when Name is empty */
	static ULandscapeInfo* Find(UWorld* World, const FString& Name, FString& OutError);
	static FString Write(ULandscapeInfo* Info);

	/** InInfo is null when the script makes a new landscape */
	FClaireonLandscapeText(UWorld* InWorld, ULandscapeInfo* InInfo) : World(InWorld), Info(InInfo) {}
	bool Run(const FString& Script, FString& OutError);
	/** Forgets assets that the script made, to be called after its undo */
	void Discard();
	/** Saves the level or the actor files that changed, and new layer infos */
	bool Save(FString& OutError);
	ULandscapeInfo* GetInfo() const { return Info; }
	const FString& GetNotes() const { return Notes; }

private:
	/** Where a brush works, everywhere when Radius is 0 */
	struct FArea
	{
		FVector2D Center = FVector2D::ZeroVector;
		double Radius = 0.0;
		/** Part of the radius where the brush fades out */
		double Falloff = 0.5;
		/** Vertices, both corners are inside */
		FIntRect Rect;
		FTransform ToWorld;
	};

	/** Words, texts in quotes and groups in brackets */
	static TArray<FString> Split(const FString& Line);
	/** Takes the word after Key out of the words */
	static bool Take(TArray<FString>& Words, const TCHAR* Key, FString& Out);
	/** The same for a number, Value stays when the key is not there */
	static bool TakeNumber(TArray<FString>& Words, const TCHAR* Key, double& Value, FString& OutError);
	/** Count of the numbers in '(1, 2)' or '(X=1,Y=2,Z=3)', 0 when it is something else */
	static int32 ParseNumbers(const FString& Text, FVector& Out);
	static bool CheckNoWords(const TArray<FString>& Words, FString& OutError);
	static double Weight(const FArea& Area, int32 X, int32 Y);
	/** Mean of the values around each one, Size counts them on each side */
	static void Blur(TArray<float>& Values, int32 Width, int32 Height, int32 Size);
	static void CollectSplines(const ULandscapeInfo* Info, TArray<ULandscapeSplineControlPoint*>& OutPoints, TArray<ULandscapeSplineSegment*>& OutSegments);

	bool RunLine(const FString& Line, FString& OutError);
	bool Create(TArray<FString>& Words, FString& OutError);
	bool RunBrush(const FString& Action, TArray<FString>& Words, FString& OutError);
	bool RunImport(TArray<FString>& Words, FString& OutError);
	bool RunEditLayer(const FString& Name, const FString& Kind, FString& OutError);
	bool RunLayer(const FString& Name, const FString& Path, FString& OutError);
	bool RunPoint(const FString& Index, const FString& Value, FString& OutError);
	bool RunSegment(const FString& Index, const FString& Value, FString& OutError);
	bool Delete(const TArray<FString>& Words, FString& OutError);
	void DeleteSegment(ULandscapeSplineSegment* Segment);

	/** Takes the area out of the words, 'all' or '(X, Y) radius 500 falloff 0.5' */
	bool TakeArea(TArray<FString>& Words, FArea& Out, FString& OutError);
	const ULandscapeEditLayerBase* GetEditLayer(ELandscapeToolTargetType Type, FString& OutError) const;
	ULandscapeLayerInfoObject* GetLayer(const FString& Name, FString& OutError) const;
	/** Heights of the ground with all edit layers, raw values */
	TArray<float> ReadGround(const FIntRect& Rect);
	/** Moves the ground to the raw values with the current edit layer */
	void WriteGround(const FIntRect& Rect, const TArray<float>& Ground, const TArray<float>& Target, const ULandscapeEditLayerBase* Layer);
	TArray<uint8> ReadWeights(const FIntRect& Rect, ULandscapeLayerInfoObject* Layer, const FGuid& EditLayer) const;
	void WriteWeights(const FIntRect& Rect, ULandscapeLayerInfoObject* Layer, const FGuid& EditLayer, const TArray<uint8>& Weights);
	/** Merges the edit layers when something changed in them */
	void Flush();
	void UpdateSplines();
	ULandscapeSplinesComponent* GetSplines();
	double RawHeight(double WorldZ) const;

	UWorld* World = nullptr;
	ULandscapeInfo* Info = nullptr;
	FGuid EditLayer;
	uint32 Pending = 0;
	/** Point or segment that the indented lines belong to */
	UObject* Block = nullptr;
	TSet<ULandscapeSplineControlPoint*> ChangedPoints;
	TSet<ULandscapeSplineSegment*> ChangedSegments;
	/** Points with a rotation in the script, others turn along their segments */
	TSet<UObject*> Rotated;
	TArray<UObject*> Made;
	FString Notes;
};
