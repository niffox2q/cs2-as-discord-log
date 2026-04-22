#include <stdio.h>
#include "as_discord_log.h"
#include "metamod_oslink.h"
#include "schemasystem/schemasystem.h"

DiscordLog g_DiscordLog;
PLUGIN_EXPOSE(DiscordLog, g_DiscordLog);
IVEngineServer2* engine = nullptr;
CGameEntitySystem* g_pGameEntitySystem = nullptr;
CEntitySystem* g_pEntitySystem = nullptr;
CGlobalVars *gpGlobals = nullptr;

IUtilsApi* g_pUtils;
IPlayersApi* g_pPlayersApi;
IAdminApi* g_pAdminApi;

IDiscordWebhookApi* g_pDiscordWebhookApi;
IDiscordBotApi* g_pDiscordBotApi;

std::map<std::string,std::string> phrases;

int g_iType = 1;
const char* g_szWebHook;
bool bPunishEnabled = false;
bool bDebug = false;
const char* g_szToken;
const char* g_szChannel;
DiscordBot* g_pDiscordBot = nullptr;

struct EmbedStructure
{
	const char* szAuthorName;
	const char* szAuthorURL;
	const char* szAuthorIcon;

	const char* szTitle;
	const char* szURL;

	const char* szDescription;
	int iColor;

	std::vector<std::tuple<const char*, const char*, bool>> hFields;

	const char* szImage;
	const char* szThumbnail;

	const char* szFooterText;
	const char* szFooterIcon;
};

struct LogStructure
{
	const char* szContent;
	EmbedStructure hEmbed;
};

std::map<std::string, LogStructure> g_mLogs;

CGameEntitySystem* GameEntitySystem()
{
	return g_pUtils->GetCGameEntitySystem();
}

void StartupServer()
{
	g_pGameEntitySystem = GameEntitySystem();
	g_pEntitySystem = g_pUtils->GetCEntitySystem();
	gpGlobals = g_pUtils->GetCGlobalVars();
}

void LoadConfig()
{
	KeyValues* hKv = new KeyValues("Logs");
	const char *pszPath = "addons/configs/admin_system/discord_log.ini";

	if (!hKv->LoadFromFile(g_pFullFileSystem, pszPath))
	{
		g_pUtils->ErrorLog("[%s] Failed to load %s", g_PLAPI->GetLogTag(), pszPath);
		return;
	}

	g_iType = hKv->GetInt("type", 1);
	g_szWebHook = hKv->GetString("webhook", "");
	g_szToken = hKv->GetString("bot_token", "");
	g_szChannel = hKv->GetString("channel_id", "");
	if(g_szToken && g_szToken[0])
		g_pDiscordBot = new DiscordBot(g_szToken);
	bPunishEnabled = hKv->GetBool("punish_enabled",true);
	bDebug = hKv->GetBool("debug_mode",false);

	FOR_EACH_TRUE_SUBKEY(hKv, hSubKey)
	{
		const char* szType = hSubKey->GetName();
		LogStructure log;

		log.szContent = hSubKey->GetString("content", "");
		KeyValues* hEmbed = hSubKey->FindKey("embed");
		if(hEmbed)
		{
			log.hEmbed.szAuthorName = hEmbed->GetString("author_name", "");
			log.hEmbed.szAuthorURL = hEmbed->GetString("author_url", "");
			log.hEmbed.szAuthorIcon = hEmbed->GetString("author_icon", "");

			log.hEmbed.szTitle = hEmbed->GetString("title", "");
			log.hEmbed.szURL = hEmbed->GetString("title_url", "");

			log.hEmbed.szDescription = hEmbed->GetString("description", "");
			log.hEmbed.iColor = hEmbed->GetInt("color", 0xFFFFFF);

			log.hEmbed.szImage = hEmbed->GetString("image", "");
			log.hEmbed.szThumbnail = hEmbed->GetString("thumbnail", "");

			log.hEmbed.szFooterText = hEmbed->GetString("footer", "");
			log.hEmbed.szFooterIcon = hEmbed->GetString("footer_icon", "");

			KeyValues* hFields = hEmbed->FindKey("fields");
			if(hFields)
			{
				FOR_EACH_SUBKEY(hFields, hField)
				{
					const char* szName = hField->GetString("name", "");
					const char* szValue = hField->GetString("value", "");
					bool bInline = hField->GetBool("inline", false);
					log.hEmbed.hFields.push_back(std::make_tuple(szName, szValue, bInline));
				}
			}
		}
		g_mLogs[szType] = log;
	}
}

void LoadTranslations() {
    phrases.clear();
    KeyValues* g_kvPhrases = new KeyValues("Phrases");
    const char *pszPath = "addons/translations/as_discord_log.phrases.txt";

    if (!g_kvPhrases->LoadFromFile(g_pFullFileSystem, pszPath))
    {
        g_pUtils->ErrorLog("%s Failed to load %s", g_PLAPI->GetLogTag(), pszPath);
        return;
    }

    const char* language = g_pUtils->GetLanguage();

    for (KeyValues *pKey = g_kvPhrases->GetFirstTrueSubKey(); pKey; pKey = pKey->GetNextTrueSubKey()) {
        phrases[std::string(pKey->GetName())] = std::string(pKey->GetString(language));
    }
    delete g_kvPhrases;
}

const char* GetTranslation(const char* key) {
    return phrases[std::string(key)].c_str();
}

bool DiscordLog::Load(PluginId id, ISmmAPI* ismm, char* error, size_t maxlen, bool late)
{
	PLUGIN_SAVEVARS();

	GET_V_IFACE_CURRENT(GetEngineFactory, g_pCVar, ICvar, CVAR_INTERFACE_VERSION);
	GET_V_IFACE_ANY(GetEngineFactory, g_pSchemaSystem, ISchemaSystem, SCHEMASYSTEM_INTERFACE_VERSION);
	GET_V_IFACE_CURRENT(GetEngineFactory, engine, IVEngineServer2, SOURCE2ENGINETOSERVER_INTERFACE_VERSION);
	GET_V_IFACE_CURRENT(GetFileSystemFactory, g_pFullFileSystem, IFileSystem, FILESYSTEM_INTERFACE_VERSION);

	g_SMAPI->AddListener( this, this );
	
	ConVar_Register(FCVAR_GAMEDLL | FCVAR_SERVER_CAN_EXECUTE | FCVAR_CLIENT_CAN_EXECUTE | FCVAR_NOTIFY);
	return true;
}

bool DiscordLog::Unload(char *error, size_t maxlen)
{
	ConVar_Unregister();
	
	return true;
}

std::vector<std::string> split(std::string s, std::string delimiter) {
    size_t pos_start = 0, pos_end, delim_len = delimiter.length();
    std::string token;
    std::vector<std::string> res;

    while ((pos_end = s.find(delimiter, pos_start)) != std::string::npos) {
        token = s.substr (pos_start, pos_end - pos_start);
        pos_start = pos_end + delim_len;
        res.push_back (token);
    }

    res.push_back (s.substr (pos_start));
    return res;
}

bool OnlyDigits(const std::string s)
{
	return s.find_first_not_of("0123456789") == std::string::npos;
}

void StrReplace(std::string& s, const std::string& search, const std::string& replace)
{
    for(size_t pos = 0; ; pos += replace.length())
    {
        pos = s.find(search, pos);
        if(pos == std::string::npos) break;
        s.erase(pos, search.length());
        s.insert(pos, replace);
    }
}

CON_COMMAND_F(mm_as_discord_log_reload,"ReloadDiscordLogger",FCVAR_CLIENT_CAN_EXECUTE){
	LoadConfig();
	LoadTranslations();
	META_CONPRINTF("%s | Config reloaded.\n",g_PLAPI->GetLogTag());
}

std::string TimeConverter(int duration) {
    int h = duration / 3600;
    int m = (duration % 3600) / 60;
    int s = duration % 60;

    std::string result;

    if (h > 0) {
        result += std::to_string(h) + " " + GetTranslation("Hours") + " ";
    }

    if (m > 0) {
        result += std::to_string(m) + " " + GetTranslation("Minutes") + " ";
    }

    if (s < 10)
        result += "0";

    result += std::to_string(s) + " " + GetTranslation("Seconds");

    return result;
}

void OnPunishAction(int adminSlot, int targetSlot, const char* reason, int PunishType, int duration, const char* pSteamID, const char* pName, int method)
{
	if (!bPunishEnabled) return;
    if(g_mLogs.find("punishments") == g_mLogs.end()) return;
    
    LogStructure log = g_mLogs["punishments"];
    Embed* hEmbed = new Embed();

    CCSPlayerController *admin = CCSPlayerController::FromSlot(adminSlot);
    std::string adminName;
    std::string adminSteamID;
    if (!admin || adminSlot == -1) {
        adminName = "Console";
        adminSteamID = "-";
    } else {
        adminName = admin->GetPlayerName();
        adminSteamID = std::to_string(admin->m_steamID);
    }


    std::string targetName;
    std::string targetSteamID;
    if (method == 1 || method == 2) {
        CCSPlayerController *target = CCSPlayerController::FromSlot(targetSlot);
        if (!target) {
            targetName = GetTranslation("Unknown");
            targetSteamID = GetTranslation("Unknown");
        } else {
            targetName = target->GetPlayerName();
            targetSteamID = std::to_string(target->m_steamID);
        }
    } else { 
        targetName = pName ? pName : GetTranslation("Unknown");
        targetSteamID = pSteamID ? pSteamID : GetTranslation("Unknown");
    }

    std::string PunishTypeName;
    switch (PunishType) {
        case 0: PunishTypeName = GetTranslation("PunishType_Ban"); break;
        case 1: PunishTypeName = GetTranslation("PunishType_MicMute"); break;
        case 2: PunishTypeName = GetTranslation("PunishType_TextMute"); break;
        case 3: PunishTypeName = GetTranslation("PunishType_AllMute"); break;
        default: PunishTypeName = std::string(GetTranslation("Unknown")) + " (" + std::to_string(PunishType) + ")";
    }

    std::string description;
    switch (method) {
        case 1: description = GetTranslation("PunishAdded"); break;
        case 2: description = GetTranslation("PunishRemoved"); break;
        case 3: description = GetTranslation("PunishAdded_Offline"); break;
        case 4: description = GetTranslation("PunishRemoved_Offline"); break;
        default: description = GetTranslation("Unknown"); break;
    }

    std::string reasonStr; 
	if (strcmp(reason,"NotSupported") == 0){
		reasonStr = GetTranslation("NotSupported");
	}
	else
	{
		reasonStr = (reason && reason[0]) ? reason : GetTranslation("Unknown");
	}
    std::string durationStr = duration == -5 ? GetTranslation("NotSupported") : TimeConverter(duration);
    
    auto ApplyReplacements = [&](std::string& text) {
        if (text.empty()) return;
        StrReplace(text, "{admin_name}", adminName);
        StrReplace(text, "{admin_steamid}", adminSteamID);
        StrReplace(text, "{target_name}", targetName);
        StrReplace(text, "{target_steamid}", targetSteamID);
        StrReplace(text, "{punish_type}", PunishTypeName);
        StrReplace(text, "{method_desc}", description);
        StrReplace(text, "{reason}", reasonStr);
        StrReplace(text, "{duration}", durationStr);
    };

    if (log.hEmbed.szAuthorName && log.hEmbed.szAuthorName[0]) {
        std::string sAuthorName = log.hEmbed.szAuthorName;
        std::string sAuthorURL = log.hEmbed.szAuthorURL ? log.hEmbed.szAuthorURL : "";
        std::string sAuthorIcon = log.hEmbed.szAuthorIcon ? log.hEmbed.szAuthorIcon : "";

        ApplyReplacements(sAuthorName);
        ApplyReplacements(sAuthorURL);
        ApplyReplacements(sAuthorIcon);

        hEmbed->SetAuthor(sAuthorName.c_str(), sAuthorURL.c_str(), sAuthorIcon.c_str());
    }

    std::string sContent = log.szContent ? log.szContent : "";
    ApplyReplacements(sContent);

    if(log.hEmbed.szTitle && log.hEmbed.szTitle[0]) {
        std::string sTitle = log.hEmbed.szTitle;
        ApplyReplacements(sTitle);
        hEmbed->SetTitle(sTitle.c_str());
    }
    if(log.hEmbed.szURL && log.hEmbed.szURL[0]) {
        std::string sURL = log.hEmbed.szURL;
        ApplyReplacements(sURL);
        hEmbed->SetURL(sURL.c_str());
    }
    if(log.hEmbed.szDescription && log.hEmbed.szDescription[0]) {
        std::string sDescription = log.hEmbed.szDescription;
        ApplyReplacements(sDescription);
        hEmbed->SetDescription(sDescription.c_str());
    }
    
    hEmbed->SetColor(log.hEmbed.iColor);

    if(log.hEmbed.szImage && log.hEmbed.szImage[0]) {
        std::string sImage = log.hEmbed.szImage;
        ApplyReplacements(sImage);
        hEmbed->SetImage(sImage.c_str());
    }
    if(log.hEmbed.szThumbnail && log.hEmbed.szThumbnail[0]) {
        std::string sThumbnail = log.hEmbed.szThumbnail;
        ApplyReplacements(sThumbnail);
        hEmbed->SetThumbnail(sThumbnail.c_str());
    }

    if(log.hEmbed.szFooterText && log.hEmbed.szFooterText[0]) {
        std::string sFooter = log.hEmbed.szFooterText;
        std::string sFooterIcon = log.hEmbed.szFooterIcon ? log.hEmbed.szFooterIcon : "";
        ApplyReplacements(sFooter);
        ApplyReplacements(sFooterIcon);
        hEmbed->SetFooter(sFooter.c_str(), sFooterIcon.c_str());
    }

    for(auto& hField : log.hEmbed.hFields) {
        std::string sName = std::get<0>(hField);
        std::string sValue = std::get<1>(hField);
        
        ApplyReplacements(sName);
        ApplyReplacements(sValue);
        
        hEmbed->AddField(sName.c_str(), sValue.c_str(), std::get<2>(hField));
    }
    
    std::vector<Embed*> embeds = {hEmbed};

    if(g_iType == 1 && g_szWebHook && g_szWebHook[0])
        g_pDiscordWebhookApi->SendWebHook(g_szWebHook, sContent.empty() ? nullptr : sContent.c_str(), embeds);
    else if(g_iType == 2 && g_szToken && g_szToken[0] && g_pDiscordBot)
        g_pDiscordBotApi->SendMessage(g_pDiscordBot, g_szChannel, sContent.empty() ? nullptr : sContent.c_str(), embeds, nullptr);
}

void OnAdminAction(int iSlot, const char* szAction, const char* szParam)
{
	if (bDebug) g_pUtils->PrintToChatAll("Discord log debug: detected action: %s", szAction);
    if(g_mLogs.find(szAction) == g_mLogs.end()) return;
    LogStructure log = g_mLogs[szAction];
    Embed* hEmbed = new Embed();
    std::vector<std::string> vParams = split(szParam, " ");
    const char* szAdminName = g_pPlayersApi->GetPlayerName(iSlot);
    const char* szUserName = "";
	const char* szSteamIDTarget = "";
	const char* szSteamIDAdmin = "";
	char szSteamIDTemp[64];
	g_SMAPI->Format(szSteamIDTemp, sizeof(szSteamIDTemp), "%lld", g_pPlayersApi->GetSteamID64(iSlot));
	szSteamIDAdmin = strdup(szSteamIDTemp);
	int iTarget = -1;
    if (vParams.size() > 0 && OnlyDigits(vParams[0])) {
		iTarget = std::stoi(vParams[0]);
		if(g_pPlayersApi->IsInGame(iTarget)) {
			szUserName = g_pPlayersApi->GetPlayerName(iTarget);
			g_SMAPI->Format(szSteamIDTemp, sizeof(szSteamIDTemp), "%lld", g_pPlayersApi->GetSteamID64(iTarget));
			szSteamIDTarget = strdup(szSteamIDTemp);
		}
    }
	
    if (!szAdminName || std::string(szAdminName).empty()) szAdminName = "";
    if (!szUserName || std::string(szUserName).empty()) szUserName = "";
	if (!szSteamIDAdmin || std::string(szSteamIDAdmin).empty()) szSteamIDAdmin = "";
	if (!szSteamIDTarget || std::string(szSteamIDTarget).empty()) szSteamIDTarget = "";

	if (log.hEmbed.szAuthorName && log.hEmbed.szAuthorName[0]) {
		std::string sAuthorName = log.hEmbed.szAuthorName;
		std::string sAuthorURL = log.hEmbed.szAuthorURL;
		if(szAdminName && szAdminName[0]) StrReplace(sAuthorName, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sAuthorName, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sAuthorName, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sAuthorName, "{target_steamid}", szSteamIDTarget);
		if (log.hEmbed.szAuthorURL && log.hEmbed.szAuthorURL[0]) {
			if(szAdminName && szAdminName[0]) StrReplace(sAuthorURL, "{admin_name}", szAdminName);
			if(szUserName && szUserName[0]) StrReplace(sAuthorURL, "{target_name}", szUserName);
			if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sAuthorURL, "{admin_steamid}", szSteamIDAdmin);
			if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sAuthorURL, "{target_steamid}", szSteamIDTarget);
		}
		hEmbed->SetAuthor(sAuthorName.c_str(), sAuthorURL.c_str(), log.hEmbed.szAuthorIcon);
	}

    std::string sContent = log.szContent;
	if(szAdminName && szAdminName[0]) StrReplace(sContent, "{admin_name}", szAdminName);
    if(szUserName && szUserName[0]) StrReplace(sContent, "{target_name}", szUserName);
	if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sContent, "{admin_steamid}", szSteamIDAdmin);
	if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sContent, "{target_steamid}", szSteamIDTarget);
	if(log.hEmbed.szTitle && log.hEmbed.szTitle[0]) {
		std::string sTitle = log.hEmbed.szTitle;
		if(szAdminName && szAdminName[0]) StrReplace(sTitle, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sTitle, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sTitle, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sTitle, "{target_steamid}", szSteamIDTarget);
		hEmbed->SetTitle(sTitle.c_str());
	}
	if(log.hEmbed.szURL && log.hEmbed.szURL[0]) {
		std::string sURL = log.hEmbed.szURL;
		if(szAdminName && szAdminName[0]) StrReplace(sURL, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sURL, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sURL, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sURL, "{target_steamid}", szSteamIDTarget);
		hEmbed->SetURL(sURL.c_str());
	}
	if(log.hEmbed.szDescription && log.hEmbed.szDescription[0]) {
		std::string sDescription = log.hEmbed.szDescription;
		if(szAdminName && szAdminName[0]) StrReplace(sDescription, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sDescription, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sDescription, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sDescription, "{target_steamid}", szSteamIDTarget);
		hEmbed->SetDescription(sDescription.c_str());
	}
    hEmbed->SetColor(log.hEmbed.iColor);

	if(log.hEmbed.szImage && log.hEmbed.szImage[0]) {
		hEmbed->SetImage(log.hEmbed.szImage);
	}
	if(log.hEmbed.szThumbnail && log.hEmbed.szThumbnail[0]) {
		hEmbed->SetThumbnail(log.hEmbed.szThumbnail);
	}
	if(log.hEmbed.szFooterText && log.hEmbed.szFooterText[0]) {
		std::string sFooter = log.hEmbed.szFooterText;
		if(szAdminName && szAdminName[0]) StrReplace(sFooter, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sFooter, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sFooter, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sFooter, "{target_steamid}", szSteamIDTarget);
		hEmbed->SetFooter(sFooter.c_str(), log.hEmbed.szFooterIcon);
	}
    for(auto& hField : log.hEmbed.hFields)
    {
        const char* szName = std::get<0>(hField);
		const char* szValue = std::get<1>(hField);

		std::string sName = szName;
		std::string sValue = szValue;
		
		if(szAdminName && szAdminName[0]) StrReplace(sName, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sName, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sName, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sName, "{target_steamid}", szSteamIDTarget);
		
		if(szAdminName && szAdminName[0]) StrReplace(sValue, "{admin_name}", szAdminName);
		if(szUserName && szUserName[0]) StrReplace(sValue, "{target_name}", szUserName);
		if(szSteamIDAdmin && szSteamIDAdmin[0]) StrReplace(sValue, "{admin_steamid}", szSteamIDAdmin);
		if(szSteamIDTarget && szSteamIDTarget[0]) StrReplace(sValue, "{target_steamid}", szSteamIDTarget);
		
        hEmbed->AddField(sName.c_str(), sValue.c_str(), std::get<2>(hField));
    }
    std::vector<Embed*> embeds = {hEmbed};

	if(g_iType == 1 && g_szWebHook && g_szWebHook[0])
    	g_pDiscordWebhookApi->SendWebHook(g_szWebHook, sContent.empty() ? nullptr : sContent.c_str(), embeds);
	else if(g_iType == 2 && g_szToken && g_szToken[0] && g_pDiscordBot)
		g_pDiscordBotApi->SendMessage(g_pDiscordBot, g_szChannel, sContent.empty() ? nullptr : sContent.c_str(), embeds, nullptr);
}

void DiscordLog::AllPluginsLoaded()
{
	char error[64];
	int ret;
	g_pUtils = (IUtilsApi *)g_SMAPI->MetaFactory(Utils_INTERFACE, &ret, NULL);
	if (ret == META_IFACE_FAILED)
	{
		g_SMAPI->Format(error, sizeof(error), "Missing Utils system plugin");
		ConColorMsg(Color(255, 0, 0, 255), "[%s] %s\n", GetLogTag(), error);
		std::string sBuffer = "meta unload "+std::to_string(g_PLID);
		engine->ServerCommand(sBuffer.c_str());
		return;
	}
	g_pPlayersApi = (IPlayersApi *)g_SMAPI->MetaFactory(Players_INTERFACE, &ret, NULL);
	if (ret == META_IFACE_FAILED)
	{
		g_pUtils->ErrorLog("[%s] Missing Players system plugin", GetLogTag());

		std::string sBuffer = "meta unload "+std::to_string(g_PLID);
		engine->ServerCommand(sBuffer.c_str());
		return;
	}
	g_pAdminApi = (IAdminApi *)g_SMAPI->MetaFactory(Admin_INTERFACE, &ret, NULL);
	if (ret == META_IFACE_FAILED)
	{
		g_pUtils->ErrorLog("[%s] Missing Admin system plugin", GetLogTag());

		std::string sBuffer = "meta unload "+std::to_string(g_PLID);
		engine->ServerCommand(sBuffer.c_str());
		return;
	}
	g_pDiscordWebhookApi = (IDiscordWebhookApi *)g_SMAPI->MetaFactory(DISCORD_WEBHOOK_INTERFACE, &ret, NULL);
	if (ret == META_IFACE_FAILED)
	{
		g_pUtils->ErrorLog("[%s] Missing Discord Core system plugin", GetLogTag());

		std::string sBuffer = "meta unload "+std::to_string(g_PLID);
		engine->ServerCommand(sBuffer.c_str());
		return;
	}
	g_pDiscordBotApi = (IDiscordBotApi *)g_SMAPI->MetaFactory(DISCORD_BOT_INTERFACE, &ret, NULL);
	if (ret == META_IFACE_FAILED)
	{
		g_pUtils->ErrorLog("[%s] Missing Discord Bot system plugin", GetLogTag());

		std::string sBuffer = "meta unload "+std::to_string(g_PLID);
		engine->ServerCommand(sBuffer.c_str());
		return;
	}

	LoadConfig();
	LoadTranslations();
	
	g_pAdminApi->OnAction(g_PLID, OnAdminAction);

	g_pAdminApi->OnPlayerPunish(g_PLID,
    [](int iSlot, int iType, int iTime, const char* szReason, int iAdminID) {
        OnPunishAction(iAdminID,iSlot,szReason,iType,iTime,"","",1);
    });

    g_pAdminApi->OnPlayerUnpunish(g_PLID,[](int iSlot, int iType, int iAdminID){
        OnPunishAction(iAdminID,iSlot,"NotSupported",iType,-5,"","",2);
    });

    g_pAdminApi->OnOfflinePlayerPunish(g_PLID,[](const char* szSteamID64, const char* szName, int iType, int iTime, const char* szReason, int iAdminID) {
        OnPunishAction(iAdminID,0,szReason,iType,iTime,szSteamID64,szName,3);
    });

	g_pUtils->StartupServer(g_PLID, StartupServer);


}

///////////////////////////////////////
const char* DiscordLog::GetLicense()
{
	return "GPL";
}

const char* DiscordLog::GetVersion()
{
	return "1.0";
}

const char* DiscordLog::GetDate()
{
	return __DATE__;
}

const char *DiscordLog::GetLogTag()
{
	return "[AS] Discord Log";
}

const char* DiscordLog::GetAuthor()
{
	return "Pisex && niffox";
}

const char* DiscordLog::GetDescription()
{
	return "[AS] Discord Log";
}

const char* DiscordLog::GetName()
{
	return "[AS] Discord Log";
}

const char* DiscordLog::GetURL()
{
	return "https://discord.gg/g798xERK5Y";
}
