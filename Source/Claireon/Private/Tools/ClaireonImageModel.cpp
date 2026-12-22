// Copyright (c) 2026 The Claireon Contributors
// SPDX-License-Identifier: MIT

#include "Tools/ClaireonImageModel.h"
#include "ClaireonLog.h"
#include "ClaireonSettings.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Misc/SecureHash.h"

FClaireonImageModel& FClaireonImageModel::Get()
{
	static FClaireonImageModel Model;
	return Model;
}

TArrayView<const FClaireonImageModel::FPart> FClaireonImageModel::Parts()
{
	// Every file is pinned to a revision and its hash
	static const FPart List[] = {
		{TEXT("sd-win-vulkan-x64.zip"), TEXT("https://github.com/leejet/stable-diffusion.cpp/releases/download/master-1288-addada6/sd-master-addada6-bin-win-vulkan-x64.zip"),
			TEXT("0dcd9653125f842912ee925caa1b2f483f1494934fcc5aff9709dcedc55032a0"), 32826391, TEXT("stable-diffusion.cpp, the program that draws, MIT")},
		{TEXT("ae.safetensors"), TEXT("https://huggingface.co/Comfy-Org/z_image_turbo/resolve/6fc90a3b1b653e935a0d175e260736de25b84df5/split_files/vae/ae.safetensors"),
			TEXT("afc8e28272cd15db3919bacdb6918ce9c1ed22e96cb12c4d5ed0fba823529e38"), 335304388, TEXT("image decoder, Apache 2.0")},
		{TEXT("Qwen3-4B-Q4_K_M.gguf"), TEXT("https://huggingface.co/Qwen/Qwen3-4B-GGUF/resolve/bc640142c66e1fdd12af0bd68f40445458f3869b/Qwen3-4B-Q4_K_M.gguf"),
			TEXT("7485fe6f11af29433bc51cab58009521f205840f5b4ae3a32fa7f92e8534fdf5"), 2497280256, TEXT("Qwen3 4B, reads the description, Apache 2.0")},
		{TEXT("z_image_turbo-Q8_0.gguf"), TEXT("https://huggingface.co/leejet/Z-Image-Turbo-GGUF/resolve/c61c0e422dc8b541b7548cf33a4ef8302b0f8085/z_image_turbo-Q8_0.gguf"),
			TEXT("df1c5baa86d1398c979495a6072dbcee79444fdb884a2445582ba0769c44e9a1"), 6577440704, TEXT("Z-Image-Turbo, the image model, Apache 2.0")},
	};
	return List;
}

FString FClaireonImageModel::Folder()
{
	const FString& Chosen = UClaireonSettings::Get()->ImageModelFolder;
	return FPaths::ConvertRelativePathToFull(Chosen.IsEmpty() ? FPaths::ProjectSavedDir() / TEXT("ClarionImages/Model") : Chosen);
}

bool FClaireonImageModel::HasPart(const FPart& Each)
{
	// The archive is deleted after it is unpacked
	return IFileManager::Get().FileSize(*(Folder() / Each.File)) == Each.Size || (&Each == &Parts()[0] && FPaths::FileExists(Folder() / TEXT("Program/sd-cli.exe")));
}

bool FClaireonImageModel::IsReady()
{
	for (const FPart& Each : Parts())
	{
		if (!HasPart(Each))
		{
			return false;
		}
	}
	return FPaths::FileExists(Folder() / TEXT("Program/sd-cli.exe"));
}

FString FClaireonImageModel::Describe() const
{
	FString Out;
	int64 Missing = 0;
	for (const FPart& Each : Parts())
	{
		const bool bHas = HasPart(Each);
		const int64 Got = FMath::Max<int64>(0, IFileManager::Get().FileSize(*(Folder() / Each.File + TEXT(".part"))));
		Missing += bHas ? 0 : Each.Size - Got;
		Out += FString::Printf(TEXT("\n%s: %s, %.0f MB, %s from %s"), bHas ? TEXT("there") : Got > 0 ? *FString::Printf(TEXT("%d%%"), static_cast<int32>(Got * 100 / Each.Size)) : TEXT("missing"),
			Each.File, Each.Size / 1e6, Each.About, *FString(Each.Url).Left(FString(Each.Url).Find(TEXT("/resolve/")) > 0 ? FString(Each.Url).Find(TEXT("/resolve/")) : MAX_int32));
	}
	const bool bLoading = Work == EWork::Download || Work == EWork::Check || Work == EWork::Unpack;
	const FString Head = IsReady() ? FString(TEXT("The image model is ready")) : FString::Printf(TEXT("The image model %s, %.1f GB to go"), bLoading ? TEXT("is being downloaded") : TEXT("is not downloaded"), Missing / 1e9);
	return Head + TEXT(", folder ") + Folder() + (LastError.IsEmpty() ? FString() : TEXT("\nlast error: ") + LastError) + Out;
}

bool FClaireonImageModel::StartDownload(FString& OutError)
{
	if (Work != EWork::None)
	{
		OutError = Work == EWork::Draw ? TEXT("a picture is being drawn, wait for it or stop it") : TEXT("the download runs already");
		return false;
	}
	uint64 Total = 0;
	uint64 Free = 0;
	int64 Needed = 0;
	for (const FPart& Each : Parts())
	{
		Needed += HasPart(Each) ? 0 : Each.Size;
	}
	IFileManager::Get().MakeDirectory(*Folder(), true);
	if (FPlatformMisc::GetDiskTotalAndFreeSpace(Folder(), Total, Free) && Free < static_cast<uint64>(Needed) + 5000000000)
	{
		OutError = FString::Printf(TEXT("%.1f GB are free in %s, the files need %.1f GB. Another folder can be set in Editor Preferences > Plugins > Claireon"), Free / 1e9, *Folder(), Needed / 1e9);
		return false;
	}
	LastError.Empty();
	Part = 0;
	NextPart();
	OutError = LastError;
	return LastError.IsEmpty();
}

void FClaireonImageModel::NextPart()
{
	while (Part < Parts().Num() && HasPart(Parts()[Part]))
	{
		++Part;
	}
	if (Part == Parts().Num())
	{
		UE_LOG(LogClaireon, Display, TEXT("[ImageModel] All files are there"));
		return;
	}
	const FPart& Next = Parts()[Part];
	const FString File = Folder() / Next.File + TEXT(".part");
	const FString System = FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) / TEXT("System32");
	if (IFileManager::Get().FileSize(*File) == Next.Size)
	{
		Launch(EWork::Check, System / TEXT("certutil.exe"), FString::Printf(TEXT("-hashfile \"%s\" SHA256"), *FPaths::ConvertRelativePathToFull(File).Replace(TEXT("/"), TEXT("\\"))));
		return;
	}
	Launch(EWork::Download, System / TEXT("curl.exe"), FString::Printf(TEXT("-sS -L --fail --retry 8 --retry-delay 5 --connect-timeout 30 -C - -o \"%s\" \"%s\""), *File, Next.Url));
}

bool FClaireonImageModel::Launch(const EWork NewWork, const FString& Program, const FString& Arguments)
{
	Output.Empty();
	FPlatformProcess::CreatePipe(ReadPipe, WritePipe);
	Process = FPlatformProcess::CreateProc(*Program, *Arguments, false, true, true, nullptr, -1, *FPaths::GetPath(Program), WritePipe);
	if (!Process.IsValid())
	{
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
		LastError = FString::Printf(TEXT("cannot start %s"), *Program);
		return false;
	}
	UE_LOG(LogClaireon, Display, TEXT("[ImageModel] %s %s"), *FPaths::GetCleanFilename(Program), *Arguments);
	Work = NewWork;
	Started = FPlatformTime::Seconds();
	if (!Ticker.IsValid())
	{
		Ticker = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateLambda([this](float)
		{
			Step();
			return true;
		}), 0.5f);
	}
	return true;
}

void FClaireonImageModel::Step()
{
	if (Work == EWork::None)
	{
		return;
	}
	const bool bRunning = FPlatformProcess::IsProcRunning(Process);
	// A full pipe would stop the program
	Output = (Output + FPlatformProcess::ReadPipe(ReadPipe)).Right(4000);
	if (bRunning && (Work != EWork::Draw || FPlatformTime::Seconds() - Started < 900.0))
	{
		return;
	}
	int32 Code = -1;
	if (bRunning)
	{
		FPlatformProcess::TerminateProc(Process, true);
		Output += TEXT("\nstopped after 15 minutes");
	}
	else
	{
		FPlatformProcess::GetProcReturnCode(Process, &Code);
	}
	FPlatformProcess::CloseProc(Process);
	FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	Finish(Code);
}

void FClaireonImageModel::Finish(const int32 Code)
{
	const EWork Done = Work;
	Work = EWork::None;
	if (Done == EWork::Draw)
	{
		const FString Half = FPaths::ChangeExtension(Target, TEXT("part.png"));
		if (Code == 0 && IFileManager::Get().Move(*Target, *Half))
		{
			UE_LOG(LogClaireon, Display, TEXT("[ImageModel] Drawn in %.1f s: %s"), FPlatformTime::Seconds() - Started, *Target);
			return;
		}
		IFileManager::Get().Delete(*Half, false, true, true);
		LastError = FString::Printf(TEXT("the picture was not drawn, code %d: %s"), Code, *Output.Right(1200).TrimStartAndEnd());
		UE_LOG(LogClaireon, Warning, TEXT("[ImageModel] %s"), *LastError);
		return;
	}
	const FPart& Each = Parts()[Part];
	const FString File = Folder() / Each.File;
	if (Code != 0)
	{
		LastError = FString::Printf(TEXT("%s: code %d %s"), Each.File, Code, *Output.Right(400).TrimStartAndEnd());
	}
	else if (Done == EWork::Download && IFileManager::Get().FileSize(*(File + TEXT(".part"))) != Each.Size)
	{
		LastError = FString::Printf(TEXT("%s has another size than expected"), Each.File);
		IFileManager::Get().Delete(*(File + TEXT(".part")));
	}
	else if (Done == EWork::Check && !Output.Replace(TEXT(" "), TEXT("")).Contains(Each.Hash))
	{
		LastError = FString::Printf(TEXT("%s has another SHA-256 than expected and was deleted"), Each.File);
		IFileManager::Get().Delete(*(File + TEXT(".part")));
	}
	if (!LastError.IsEmpty())
	{
		UE_LOG(LogClaireon, Warning, TEXT("[ImageModel] %s"), *LastError);
		return;
	}
	if (Done == EWork::Check && Part > 0)
	{
		IFileManager::Get().Move(*File, *(File + TEXT(".part")));
	}
	else if (Done == EWork::Check)
	{
		IFileManager::Get().MakeDirectory(*(Folder() / TEXT("Program")), true);
		Launch(EWork::Unpack, FPlatformMisc::GetEnvironmentVariable(TEXT("SystemRoot")) / TEXT("System32/tar.exe"), FString::Printf(TEXT("-xf \"%s.part\" -C \"%s\""), *File, *(Folder() / TEXT("Program"))));
		return;
	}
	else if (Done == EWork::Unpack)
	{
		IFileManager::Get().Delete(*(File + TEXT(".part")));
		if (!HasPart(Each))
		{
			LastError = TEXT("the archive has no sd-cli.exe");
			return;
		}
	}
	NextPart();
}

bool FClaireonImageModel::Draw(const FRequest& Request, const double Seconds, FString& OutFile, FString& OutError)
{
	const FString Key = FString::Printf(TEXT("%s|%d|%d|%d|%d|%s"), *Request.Prompt, Request.Width, Request.Height, Request.Seed, Request.bTile, Parts().Last().Hash);
	const FString Pictures = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("ClarionImages/Pictures"));
	const FTCHARToUTF8 Bytes(*Key);
	OutFile = Pictures / FMD5::HashBytes(reinterpret_cast<const uint8*>(Bytes.Get()), Bytes.Length()) + TEXT(".png");
	const double End = FPlatformTime::Seconds() + Seconds;
	bool bStarted = Work == EWork::Draw && Target == OutFile;
	for (;;)
	{
		if (FPaths::FileExists(OutFile))
		{
			return true;
		}
		if (Work == EWork::None && bStarted)
		{
			OutError = LastError;
			return false;
		}
		if (Work == EWork::None)
		{
			if (!IsReady())
			{
				OutError = TEXT("the image model is not downloaded, image_model_setup tells the user what it takes");
				return false;
			}
			const FString Words = Pictures / TEXT("Prompt.txt");
			if (!FFileHelper::SaveStringToFile(Request.Prompt, *Words, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM))
			{
				OutError = FString::Printf(TEXT("cannot write %s"), *Words);
				return false;
			}
			LastError.Empty();
			Target = OutFile;
			bStarted = true;
			const FString Arguments = FString::Printf(TEXT("--diffusion-model \"%s\" --llm \"%s\" --vae \"%s\" --prompt-file \"%s\" -W %d -H %d -s %d --steps 8 --cfg-scale 1.0 --offload-to-cpu --disable-image-metadata%s -o \"%s\""),
				*(Folder() / Parts()[3].File), *(Folder() / Parts()[2].File), *(Folder() / Parts()[1].File), *Words, Request.Width, Request.Height, Request.Seed,
				Request.bTile ? TEXT(" --circular") : TEXT(""), *FPaths::ChangeExtension(OutFile, TEXT("part.png")));
			if (!Launch(EWork::Draw, Folder() / TEXT("Program/sd-cli.exe"), Arguments))
			{
				OutError = LastError;
				return false;
			}
		}
		if (FPlatformTime::Seconds() > End)
		{
			OutError = Work != EWork::Draw ? TEXT("the image model is still being downloaded") : bStarted ? TEXT("the picture is still being drawn, ask again in some seconds") : TEXT("another picture is being drawn, ask again in some seconds");
			return false;
		}
		FPlatformProcess::Sleep(0.05f);
		Step();
	}
}

void FClaireonImageModel::Stop()
{
	if (Ticker.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(Ticker);
		Ticker.Reset();
	}
	if (Work != EWork::None)
	{
		Work = EWork::None;
		FPlatformProcess::TerminateProc(Process, true);
		FPlatformProcess::CloseProc(Process);
		FPlatformProcess::ClosePipe(ReadPipe, WritePipe);
	}
}
