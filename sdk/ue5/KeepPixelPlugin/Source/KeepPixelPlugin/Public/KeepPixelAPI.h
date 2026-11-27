#pragma once
#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"
#include "KeepPixelAPI.generated.h"

USTRUCT(BlueprintType)
struct FKeepPixelProfile
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString GlobalID;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Username;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Name;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Avatar;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Banner;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Bio;
};
USTRUCT(BlueprintType)
struct FKeepPixelFriend
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString GlobalID;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Username;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Name;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Avatar;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Presence;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString GameID;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString GameTitle;
};
UENUM(BlueprintType)
enum class EKeepPixelPresence : uint8 { InGame, Away };

// Keep Pixel Net v1: a lobby hosted by a player, reached through Keep Pixel Relay.
USTRUCT(BlueprintType)
struct FKeepPixelLobby
{
    GENERATED_BODY()
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString ID;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString HostID;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString HostName;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString HostAvatar;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Name;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Map;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Version;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") int32 Players = 0;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") int32 MaxPlayers = 0;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Status;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString Visibility;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") FString RelayHost;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") int32 RelayPort = 0;
    UPROPERTY(BlueprintReadOnly, Category="Keep Pixel") bool bFriend = false;
};
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FKeepPixelProfileResult, bool, Success, const FKeepPixelProfile&, Profile, const FString&, Error);
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FKeepPixelFriendsResult, bool, Success, const TArray<FKeepPixelFriend>&, Friends, const FString&, Error);
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FKeepPixelLicenseResult, bool, Success, bool, Owned, const FString&, Error);
DECLARE_DYNAMIC_DELEGATE_TwoParams(FKeepPixelResult, bool, Success, const FString&, Error);
// Ticket: for HOST_HELLO / CLIENT_HELLO to the relay, valid 120 s. ErrorCode: lobby_full, version_mismatch, not_allowed...
DECLARE_DYNAMIC_DELEGATE_FiveParams(FKeepPixelLobbyResult, bool, Success, const FKeepPixelLobby&, Lobby, const FString&, Ticket, const FString&, ErrorCode, const FString&, Error);
DECLARE_DYNAMIC_DELEGATE_ThreeParams(FKeepPixelLobbiesResult, bool, Success, const TArray<FKeepPixelLobby>&, Lobbies, const FString&, Error);

UCLASS()
class KEEPPIXELPLUGIN_API UKeepPixelAPI : public UBlueprintFunctionLibrary
{
    GENERATED_BODY()
public:
    // Call at GameInstance Init. In the editor, use the SDK development host.
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|SDK")
    static bool InitializeFromLauncher(FString& Error);
    UFUNCTION(BlueprintPure, Category="Keep Pixel|SDK")
    static int32 GetGameID();
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Profile")
    static void GetUserProfile(FKeepPixelProfileResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Friends")
    static void GetFriendsList(FKeepPixelFriendsResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|License")
    static void CheckLicense(FKeepPixelLicenseResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Presence")
    static void SetPresence(EKeepPixelPresence Presence, FKeepPixelResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Overlay")
    static void SetOverlayVisible(bool Visible, FKeepPixelResult Completed);

    // Lobbies (Keep Pixel Net v1). One lobby per host; send a heartbeat every 15 s or it expires after 45 s.
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Lobbies")
    static void CreateLobby(int32 MaxPlayers, const FString& Map, const FString& Name, const FString& Version, bool bPublic, FKeepPixelLobbyResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Lobbies")
    static void HeartbeatLobby(const FString& LobbyID, int32 Players, bool bRacing, FKeepPixelResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Lobbies")
    static void CloseLobby(const FString& LobbyID, FKeepPixelResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Lobbies")
    static void ListLobbies(FKeepPixelLobbiesResult Completed);
    UFUNCTION(BlueprintCallable, Category="Keep Pixel|Lobbies")
    static void JoinLobby(const FString& LobbyID, const FString& Version, FKeepPixelLobbyResult Completed);
};
