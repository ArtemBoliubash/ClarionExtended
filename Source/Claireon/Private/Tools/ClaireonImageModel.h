// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#pragma once

#include "Containers/Ticker.h"
#include "CoreMinimal.h"
#include "HAL/PlatformProcess.h"

/** Draws pictures from a description with a local model that is downloaded on request */
class FClaireonImageModel
{
public:
	struct FRequest
	{
		FString Prompt;
		int32 Width = 1024;
		int32 Height = 1024;
		int32 Seed = 1;
		bool bTile = false;
	};

	static FClaireonImageModel& Get();

	/** Whether everything that is needed is on the disk */
	static bool IsReady();

	/** Files with their source, size and licence, and what is there already */
	FString Describe() const;

	/** Gets the missing files one after another, goes on where an earlier download stopped */
	bool StartDownload(FString& OutError);

	/** Gives the picture, an unfinished one is still drawn after Seconds and the error says so */
	bool Draw(const FRequest& Request, double Seconds, FString& OutFile, FString& OutError);

	/** Ends the program that runs now */
	void Stop();

private:
	struct FPart
	{
		const TCHAR* File;
		const TCHAR* Url;
		const TCHAR* Hash;
		int64 Size;
		const TCHAR* About;
	};

	enum class EWork : uint8
	{
		None,
		Download,
		Check,
		Unpack,
		Draw
	};

	static TArrayView<const FPart> Parts();
	static FString Folder();
	static bool HasPart(const FPart& Each);

	/** Follows the running program and starts the next one */
	void Step();
	void NextPart();
	bool Launch(EWork NewWork, const FString& Program, const FString& Arguments);
	void Finish(int32 Code);

	EWork Work = EWork::None;
	int32 Part = 0;
	FProcHandle Process;
	void* ReadPipe = nullptr;
	void* WritePipe = nullptr;
	FString Output;
	FString LastError;
	/** Picture that is drawn now */
	FString Target;
	double Started = 0.0;
	FTSTicker::FDelegateHandle Ticker;
};
