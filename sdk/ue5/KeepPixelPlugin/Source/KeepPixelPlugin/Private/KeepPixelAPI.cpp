#include "KeepPixelAPI.h"
#include "HAL/PlatformMisc.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Dom/JsonObject.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "Internationalization/Regex.h"

namespace {
struct FContext { FString URL; FString Capability; int32 GameID = 0; };
bool Context(FContext& Out, FString& Error)
{
    Out.URL = FPlatformMisc::GetEnvironmentVariable(TEXT("KEEPPIXEL_SDK_URL"));
    Out.Capability = FPlatformMisc::GetEnvironmentVariable(TEXT("KEEPPIXEL_SDK_TOKEN"));
    const FString ID = FPlatformMisc::GetEnvironmentVariable(TEXT("KEEPPIXEL_GAME_ID"));
    FRegexMatcher Match(FRegexPattern(TEXT("^http://127\\.0\\.0\\.1:([0-9]{1,5})/v1$")), Out.URL);
    if (!Match.FindNext() || Out.Capability.Len() != 43 || !ID.IsNumeric() ||
        !LexTryParseString(Out.GameID, *ID) || Out.GameID <= 0)
    { Error = TEXT("Launch this game from Keep Pixel; SDK environment is missing or invalid."); return false; }
    const int32 Port = FCString::Atoi(*Match.GetCaptureGroup(1));
    if (Port < 1 || Port > 65535) { Error = TEXT("Invalid local SDK port."); return false; }
    for (const TCHAR C : Out.Capability)
        if (!FChar::IsAlnum(C) && C != TEXT('_') && C != TEXT('-'))
        { Error = TEXT("Invalid local SDK capability."); return false; }
    Error.Reset(); return true;
}
using FResult = TFunction<void(bool, const TSharedPtr<FJsonValue>&, const FString&)>;
// The error code of the last failed request (game thread), for lobby errors.
FString GLastCode;
void Send(const FString& Verb, const FString& Path, const TSharedPtr<FJsonObject>& Body, FResult Done)
{
    FContext C; FString Error;
    if (!Context(C, Error)) { Done(false, nullptr, Error); return; }
    auto Request = FHttpModule::Get().CreateRequest();
    Request->SetURL(C.URL + Path);
    Request->SetVerb(Verb);
    Request->SetTimeout(8.0f);
    Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + C.Capability);
    Request->SetHeader(TEXT("Accept"), TEXT("application/json"));
    if (Body.IsValid()) {
        FString Content;
        FJsonSerializer::Serialize(Body.ToSharedRef(), TJsonWriterFactory<>::Create(&Content));
        Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
        Request->SetContentAsString(Content);
    }
    Request->OnProcessRequestComplete().BindLambda([Done](FHttpRequestPtr, FHttpResponsePtr Response, bool Connected) {
        if (!Connected || !Response.IsValid()) { Done(false, nullptr, TEXT("Keep Pixel launcher is unavailable.")); return; }
        if (Response->GetContentLength() > 1024 * 1024) { Done(false, nullptr, TEXT("SDK response exceeds limit.")); return; }
        TSharedPtr<FJsonObject> Envelope;
        if (!FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Envelope) || !Envelope.IsValid())
        { Done(false, nullptr, TEXT("Invalid SDK response.")); return; }
        bool OK = false;
        Envelope->TryGetBoolField(TEXT("ok"), OK);
        if (!OK || Response->GetResponseCode() != 200) {
            FString Message = FString::Printf(TEXT("SDK request failed (HTTP %d)."), Response->GetResponseCode());
            const TSharedPtr<FJsonObject>* Failure = nullptr;
            if (Envelope->TryGetObjectField(TEXT("error"), Failure) && Failure && Failure->IsValid())
            {
                (*Failure)->TryGetStringField(TEXT("message"), Message);
                (*Failure)->TryGetStringField(TEXT("code"), GLastCode);
            }
            Done(false, nullptr, Message); return;
        }
        const TSharedPtr<FJsonValue> Data = Envelope->TryGetField(TEXT("data"));
        if (!Data.IsValid()) { Done(false, nullptr, TEXT("SDK response has no data.")); return; }
        GLastCode.Reset();
        Done(true, Data, TEXT(""));
    });
    if (!Request->ProcessRequest()) Done(false, nullptr, TEXT("Cannot start SDK request."));
}
FString String(const TSharedPtr<FJsonObject>& Object, const TCHAR* Key) {
    FString Value; Object->TryGetStringField(Key, Value); return Value;
}
FString GameID(const TSharedPtr<FJsonObject>& Object) {
    double Value = 0;
    if (Object->TryGetNumberField(TEXT("game_id"), Value)) return FString::Printf(TEXT("%.0f"), Value);
    return String(Object, TEXT("game_id"));
}
}

bool UKeepPixelAPI::InitializeFromLauncher(FString& Error) { FContext C; return Context(C, Error); }
int32 UKeepPixelAPI::GetGameID() { FContext C; FString Error; return Context(C, Error) ? C.GameID : 0; }
void UKeepPixelAPI::GetUserProfile(FKeepPixelProfileResult Completed)
{
    Send(TEXT("GET"), TEXT("/profile"), nullptr, [Completed](bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error) {
        FKeepPixelProfile P;
        const bool Valid = OK && Data.IsValid() && Data->Type == EJson::Object;
        if (Valid) {
            const auto O = Data->AsObject();
            P.GlobalID = String(O, TEXT("global_id")); P.Username = String(O, TEXT("username"));
            P.Name = String(O, TEXT("name")); P.Avatar = String(O, TEXT("avatar"));
            P.Banner = String(O, TEXT("banner")); P.Bio = String(O, TEXT("bio"));
        }
        Completed.ExecuteIfBound(Valid, P, Valid ? FString() : (Error.IsEmpty() ? FString(TEXT("Invalid profile response.")) : Error));
    });
}
void UKeepPixelAPI::GetFriendsList(FKeepPixelFriendsResult Completed)
{
    Send(TEXT("GET"), TEXT("/friends"), nullptr, [Completed](bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error) {
        TArray<FKeepPixelFriend> Friends;
        bool Valid = OK && Data.IsValid() && Data->Type == EJson::Array;
        if (Valid) for (const auto& V : Data->AsArray()) {
            if (!V.IsValid() || V->Type != EJson::Object) { Valid = false; break; }
            const auto O = V->AsObject(); FKeepPixelFriend F;
            F.GlobalID = String(O, TEXT("global_id")); F.Username = String(O, TEXT("username"));
            F.Name = String(O, TEXT("name")); F.Avatar = String(O, TEXT("avatar"));
            F.Presence = String(O, TEXT("presence")); F.GameID = GameID(O); F.GameTitle = String(O, TEXT("game_title")); Friends.Add(F);
        }
        if (!Valid) Friends.Reset();
        Completed.ExecuteIfBound(Valid, Friends, Valid ? FString() : (Error.IsEmpty() ? FString(TEXT("Invalid friends response.")) : Error));
    });
}
void UKeepPixelAPI::CheckLicense(FKeepPixelLicenseResult Completed)
{
    Send(TEXT("GET"), TEXT("/license"), nullptr, [Completed](bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error) {
        bool Owned = false;
        const bool Valid = OK && Data.IsValid() && Data->Type == EJson::Object && Data->AsObject()->TryGetBoolField(TEXT("owned"), Owned);
        Completed.ExecuteIfBound(Valid, Owned, Valid ? FString() : (Error.IsEmpty() ? FString(TEXT("Invalid license response.")) : Error));
    });
}
void UKeepPixelAPI::SetPresence(EKeepPixelPresence Presence, FKeepPixelResult Completed)
{
    auto Body = MakeShared<FJsonObject>();
    Body->SetStringField(TEXT("status"), Presence == EKeepPixelPresence::Away ? TEXT("away") : TEXT("in_game"));
    Send(TEXT("POST"), TEXT("/presence"), Body, [Completed](bool OK, const TSharedPtr<FJsonValue>&, const FString& Error) { Completed.ExecuteIfBound(OK, Error); });
}
void UKeepPixelAPI::SetOverlayVisible(bool Visible, FKeepPixelResult Completed)
{
    auto Body = MakeShared<FJsonObject>(); Body->SetBoolField(TEXT("visible"), Visible);
    Send(TEXT("POST"), TEXT("/overlay"), Body, [Completed](bool OK, const TSharedPtr<FJsonValue>&, const FString& Error) { Completed.ExecuteIfBound(OK, Error); });
}

namespace {
bool IsLobbyID(const FString& ID)
{
    if (ID.Len() != 36) return false;
    for (const TCHAR C : ID) if (!FChar::IsHexDigit(C) && C != TEXT('-')) return false;
    return true;
}
FKeepPixelLobby ParseLobby(const TSharedPtr<FJsonObject>& O)
{
    FKeepPixelLobby L;
    L.ID = String(O, TEXT("id")); L.Name = String(O, TEXT("name")); L.Map = String(O, TEXT("map"));
    L.Version = String(O, TEXT("version")); L.Status = String(O, TEXT("status")); L.Visibility = String(O, TEXT("visibility"));
    O->TryGetNumberField(TEXT("players"), L.Players); O->TryGetNumberField(TEXT("max_players"), L.MaxPlayers);
    O->TryGetBoolField(TEXT("friend"), L.bFriend);
    const TSharedPtr<FJsonObject>* Host = nullptr;
    if (O->TryGetObjectField(TEXT("host"), Host) && Host && Host->IsValid())
    { L.HostID = String(*Host, TEXT("global_id")); L.HostName = String(*Host, TEXT("name")); L.HostAvatar = String(*Host, TEXT("avatar")); }
    const TSharedPtr<FJsonObject>* Relay = nullptr;
    if (O->TryGetObjectField(TEXT("relay"), Relay) && Relay && Relay->IsValid())
    { L.RelayHost = String(*Relay, TEXT("host")); (*Relay)->TryGetNumberField(TEXT("port"), L.RelayPort); }
    return L;
}
void LobbyReply(FKeepPixelLobbyResult Completed, bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error, bool bWrapped)
{
    FKeepPixelLobby L; FString Ticket;
    bool Valid = OK && Data.IsValid() && Data->Type == EJson::Object;
    if (Valid) {
        const TSharedPtr<FJsonObject> O = Data->AsObject();
        Ticket = String(O, TEXT("ticket"));
        const TSharedPtr<FJsonObject>* Inner = nullptr;
        if (bWrapped) Valid = O->TryGetObjectField(TEXT("lobby"), Inner) && Inner && Inner->IsValid();
        if (Valid) L = ParseLobby(bWrapped ? *Inner : O);
        Valid = Valid && !L.ID.IsEmpty() && !Ticket.IsEmpty();
    }
    Completed.ExecuteIfBound(Valid, L, Ticket, Valid ? FString() : GLastCode,
        Valid ? FString() : (Error.IsEmpty() ? FString(TEXT("Invalid lobby response.")) : Error));
}
}

void UKeepPixelAPI::CreateLobby(int32 MaxPlayers, const FString& Map, const FString& Name, const FString& Version, bool bPublic, FKeepPixelLobbyResult Completed)
{
    auto Body = MakeShared<FJsonObject>();
    Body->SetNumberField(TEXT("max_players"), FMath::Clamp(MaxPlayers, 2, 16));
    Body->SetStringField(TEXT("map"), Map.Left(64)); Body->SetStringField(TEXT("name"), Name.Left(40));
    Body->SetStringField(TEXT("version"), Version.Left(40)); Body->SetStringField(TEXT("visibility"), bPublic ? TEXT("public") : TEXT("friends"));
    Send(TEXT("POST"), TEXT("/lobbies"), Body, [Completed](bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error) { LobbyReply(Completed, OK, Data, Error, false); });
}
void UKeepPixelAPI::HeartbeatLobby(const FString& LobbyID, int32 Players, bool bRacing, FKeepPixelResult Completed)
{
    if (!IsLobbyID(LobbyID)) { Completed.ExecuteIfBound(false, TEXT("Invalid lobby ID.")); return; }
    auto Body = MakeShared<FJsonObject>();
    Body->SetNumberField(TEXT("players"), FMath::Max(0, Players)); Body->SetStringField(TEXT("status"), bRacing ? TEXT("racing") : TEXT("open"));
    Send(TEXT("POST"), TEXT("/lobbies/") + LobbyID + TEXT("/heartbeat"), Body, [Completed](bool OK, const TSharedPtr<FJsonValue>&, const FString& Error) { Completed.ExecuteIfBound(OK, Error); });
}
void UKeepPixelAPI::CloseLobby(const FString& LobbyID, FKeepPixelResult Completed)
{
    if (!IsLobbyID(LobbyID)) { Completed.ExecuteIfBound(false, TEXT("Invalid lobby ID.")); return; }
    Send(TEXT("DELETE"), TEXT("/lobbies/") + LobbyID, nullptr, [Completed](bool OK, const TSharedPtr<FJsonValue>&, const FString& Error) { Completed.ExecuteIfBound(OK, Error); });
}
void UKeepPixelAPI::ListLobbies(FKeepPixelLobbiesResult Completed)
{
    Send(TEXT("GET"), TEXT("/lobbies"), nullptr, [Completed](bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error) {
        TArray<FKeepPixelLobby> Lobbies;
        bool Valid = OK && Data.IsValid() && Data->Type == EJson::Array;
        if (Valid) for (const auto& V : Data->AsArray()) {
            if (!V.IsValid() || V->Type != EJson::Object) { Valid = false; break; }
            Lobbies.Add(ParseLobby(V->AsObject()));
        }
        if (!Valid) Lobbies.Reset();
        Completed.ExecuteIfBound(Valid, Lobbies, Valid ? FString() : (Error.IsEmpty() ? FString(TEXT("Invalid lobbies response.")) : Error));
    });
}
void UKeepPixelAPI::JoinLobby(const FString& LobbyID, const FString& Version, FKeepPixelLobbyResult Completed)
{
    if (!IsLobbyID(LobbyID)) { Completed.ExecuteIfBound(false, FKeepPixelLobby(), FString(), TEXT("invalid_request"), TEXT("Invalid lobby ID.")); return; }
    auto Body = MakeShared<FJsonObject>(); Body->SetStringField(TEXT("version"), Version.Left(40));
    Send(TEXT("POST"), TEXT("/lobbies/") + LobbyID + TEXT("/join"), Body, [Completed](bool OK, const TSharedPtr<FJsonValue>& Data, const FString& Error) { LobbyReply(Completed, OK, Data, Error, true); });
}
