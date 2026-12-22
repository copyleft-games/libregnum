/* lrg-steam-types.h - Pure C declarations for Steam API types
 *
 * Copyright 2025 Zach Podbielniak
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * This file is part of Libregnum.
 *
 * This header provides pure C declarations for the Steam flat API types
 * and functions. It does NOT include the Steam SDK headers, which require
 * C++. Instead, it declares only the types and functions needed by
 * Libregnum's Steam wrappers.
 *
 * At link time, these declarations resolve against the Steam library
 * (libsteam_api.so on Linux, steam_api64.dll on Windows).
 */

#ifndef LRG_STEAM_TYPES_H
#define LRG_STEAM_TYPES_H

#include <glib.h>
#include <stdint.h>
#include <stdbool.h>

G_BEGIN_DECLS

#ifdef LRG_ENABLE_STEAM

/*
 * Steam API types
 * These are forward declarations matching the Steam SDK types.
 */

/* Opaque interface pointers */
typedef struct ISteamUser_t      *ISteamUser;
typedef struct ISteamFriends_t   *ISteamFriends;
typedef struct ISteamUtils_t     *ISteamUtils;
typedef struct ISteamUserStats_t *ISteamUserStats;
typedef struct ISteamRemoteStorage_t *ISteamRemoteStorage;
typedef struct ISteamInput_t     *ISteamInput;
typedef struct ISteamUGC_t       *ISteamUGC;

/* Steam ID type (64-bit unsigned) */
typedef uint64_t SteamID;

/* Steam API call handle */
typedef uint64_t SteamAPICall_t;

/* Application ID type */
typedef uint32_t AppId_t;

/* UGC (Workshop) types */
typedef uint64_t PublishedFileId_t;
typedef uint64_t UGCQueryHandle_t;
typedef uint64_t UGCUpdateHandle_t;
typedef uint64_t UGCHandle_t;

/* UGC item state flags */
typedef enum
{
    k_EItemStateNone            = 0,
    k_EItemStateSubscribed      = 1,
    k_EItemStateLegacyItem      = 2,
    k_EItemStateInstalled       = 4,
    k_EItemStateNeedsUpdate     = 8,
    k_EItemStateDownloading     = 16,
    k_EItemStateDownloadPending = 32
} EItemState;

/* UGC query types */
typedef enum
{
    k_EUGCQuery_RankedByVote                                  = 0,
    k_EUGCQuery_RankedByPublicationDate                       = 1,
    k_EUGCQuery_AcceptedForGameRankedByAcceptanceDate         = 2,
    k_EUGCQuery_RankedByTrend                                 = 3,
    k_EUGCQuery_FavoritedByFriendsRankedByPublicationDate     = 4,
    k_EUGCQuery_CreatedByFriendsRankedByPublicationDate       = 5,
    k_EUGCQuery_RankedByNumTimesReported                      = 6,
    k_EUGCQuery_CreatedByFollowedUsersRankedByPublicationDate = 7,
    k_EUGCQuery_NotYetRated                                   = 8,
    k_EUGCQuery_RankedByTotalVotesAsc                         = 9,
    k_EUGCQuery_RankedByVotesUp                               = 10,
    k_EUGCQuery_RankedByTextSearch                            = 11,
    k_EUGCQuery_RankedByTotalUniqueSubscriptions              = 12,
    k_EUGCQuery_RankedByPlaytimeTrend                         = 13,
    k_EUGCQuery_RankedByTotalPlaytime                         = 14,
    k_EUGCQuery_RankedByAveragePlaytimeTrend                  = 15,
    k_EUGCQuery_RankedByLifetimeAveragePlaytime               = 16,
    k_EUGCQuery_RankedByPlaytimeSessionsTrend                 = 17,
    k_EUGCQuery_RankedByLifetimePlaytimeSessions              = 18,
    k_EUGCQuery_RankedByLastUpdatedDate                       = 19
} EUGCQuery;

/* UGC matching type */
typedef enum
{
    k_EUGCMatchingUGCType_Items              = 0,
    k_EUGCMatchingUGCType_Items_Mtx          = 1,
    k_EUGCMatchingUGCType_Items_ReadyToUse   = 2,
    k_EUGCMatchingUGCType_Collections        = 3,
    k_EUGCMatchingUGCType_Artwork            = 4,
    k_EUGCMatchingUGCType_Videos             = 5,
    k_EUGCMatchingUGCType_Screenshots        = 6,
    k_EUGCMatchingUGCType_AllGuides          = 7,
    k_EUGCMatchingUGCType_WebGuides          = 8,
    k_EUGCMatchingUGCType_IntegratedGuides   = 9,
    k_EUGCMatchingUGCType_UsableInGame       = 10,
    k_EUGCMatchingUGCType_ControllerBindings = 11,
    k_EUGCMatchingUGCType_GameManagedItems   = 12,
    k_EUGCMatchingUGCType_All                = ~0
} EUGCMatchingUGCType;

/* UGC update result */
typedef enum
{
    k_EResultOK                 = 1,
    k_EResultFail               = 2,
    k_EResultInvalidParam       = 8,
    k_EResultAccessDenied       = 15,
    k_EResultTimeout            = 16,
    k_EResultFileNotFound       = 9,
    k_EResultLimitExceeded      = 25,
    k_EResultDuplicateRequest   = 29,
    k_EResultInsufficientPrivilege = 24
} EResult;

/* UGC file type */
typedef enum
{
    k_EWorkshopFileTypeCommunity              = 0,
    k_EWorkshopFileTypeMicrotransaction       = 1,
    k_EWorkshopFileTypeCollection             = 2,
    k_EWorkshopFileTypeArt                    = 3,
    k_EWorkshopFileTypeVideo                  = 4,
    k_EWorkshopFileTypeScreenshot             = 5,
    k_EWorkshopFileTypeGame                   = 6,
    k_EWorkshopFileTypeSoftware               = 7,
    k_EWorkshopFileTypeConcept                = 8,
    k_EWorkshopFileTypeWebGuide               = 9,
    k_EWorkshopFileTypeIntegratedGuide        = 10,
    k_EWorkshopFileTypeMerch                  = 11,
    k_EWorkshopFileTypeControllerBinding      = 12,
    k_EWorkshopFileTypeSteamworksAccessInvite = 13,
    k_EWorkshopFileTypeSteamVideo             = 14,
    k_EWorkshopFileTypeGameManagedItem        = 15
} EWorkshopFileType;

/* UGC item visibility */
typedef enum
{
    k_ERemoteStoragePublishedFileVisibilityPublic      = 0,
    k_ERemoteStoragePublishedFileVisibilityFriendsOnly = 1,
    k_ERemoteStoragePublishedFileVisibilityPrivate     = 2,
    k_ERemoteStoragePublishedFileVisibilityUnlisted    = 3
} ERemoteStoragePublishedFileVisibility;

/* Query details structure (subset of SteamUGCDetails_t) */
typedef struct
{
    PublishedFileId_t m_nPublishedFileId;
    EResult           m_eResult;
    EWorkshopFileType m_eFileType;
    AppId_t           m_nCreatorAppID;
    AppId_t           m_nConsumerAppID;
    char              m_rgchTitle[129];
    char              m_rgchDescription[8000];
    uint64_t          m_ulSteamIDOwner;
    uint32_t          m_rtimeCreated;
    uint32_t          m_rtimeUpdated;
    ERemoteStoragePublishedFileVisibility m_eVisibility;
    bool              m_bBanned;
    bool              m_bAcceptedForUse;
    bool              m_bTagsTruncated;
    char              m_rgchTags[1025];
    UGCHandle_t       m_hFile;
    UGCHandle_t       m_hPreviewFile;
    char              m_pchFileName[260];
    int32_t           m_nFileSize;
    int32_t           m_nPreviewFileSize;
    char              m_rgchURL[256];
    uint32_t          m_unVotesUp;
    uint32_t          m_unVotesDown;
    float             m_flScore;
    uint32_t          m_unNumChildren;
} SteamUGCDetails_t;

/* Initialization result enum */
typedef enum
{
    k_ESteamAPIInitResult_OK = 0,
    k_ESteamAPIInitResult_FailedGeneric = 1,
    k_ESteamAPIInitResult_NoSteamClient = 2,
    k_ESteamAPIInitResult_VersionMismatch = 3
} ESteamAPIInitResult;

/* Error message buffer */
typedef char SteamErrMsg[1024];

/*
 * Steam API function declarations
 * These match the signatures in steam_api_flat.h.  They are imports from
 * libsteam_api, so they must keep default visibility: G_GNUC_INTERNAL
 * (hidden) on an undefined symbol makes the linker refuse to resolve it
 * from another shared object.
 */

/* Core initialization/shutdown */
ESteamAPIInitResult SteamAPI_InitFlat (SteamErrMsg *pOutErrMsg);
void SteamAPI_Shutdown (void);
void SteamAPI_RunCallbacks (void);

/* Interface accessors */
ISteamUser        *SteamAPI_SteamUser_v023 (void);
ISteamFriends     *SteamAPI_SteamFriends_v018 (void);
ISteamUtils       *SteamAPI_SteamUtils_v011 (void);
ISteamUserStats   *SteamAPI_SteamUserStats_v013 (void);
ISteamRemoteStorage *SteamAPI_SteamRemoteStorage_v016 (void);

/* ISteamUser functions */
bool     SteamAPI_ISteamUser_BLoggedOn (ISteamUser *self);
SteamID  SteamAPI_ISteamUser_GetSteamID (ISteamUser *self);

/* ISteamFriends functions */
const char *SteamAPI_ISteamFriends_GetPersonaName (ISteamFriends *self);
bool SteamAPI_ISteamFriends_SetRichPresence (ISteamFriends *self,
                                                             const char *pchKey,
                                                             const char *pchValue);
void SteamAPI_ISteamFriends_ClearRichPresence (ISteamFriends *self);

/* ISteamUtils functions */
uint32_t SteamAPI_ISteamUtils_GetAppID (ISteamUtils *self);

/* ISteamUserStats functions (achievements and stats) */
bool SteamAPI_ISteamUserStats_GetAchievement (ISteamUserStats *self,
                                                              const char *pchName,
                                                              bool *pbAchieved);
bool SteamAPI_ISteamUserStats_SetAchievement (ISteamUserStats *self,
                                                              const char *pchName);
bool SteamAPI_ISteamUserStats_ClearAchievement (ISteamUserStats *self,
                                                                const char *pchName);
bool SteamAPI_ISteamUserStats_StoreStats (ISteamUserStats *self);
bool SteamAPI_ISteamUserStats_GetStatInt32 (ISteamUserStats *self,
                                                            const char *pchName,
                                                            int32_t *pData);
bool SteamAPI_ISteamUserStats_GetStatFloat (ISteamUserStats *self,
                                                            const char *pchName,
                                                            float *pData);
bool SteamAPI_ISteamUserStats_SetStatInt32 (ISteamUserStats *self,
                                                            const char *pchName,
                                                            int32_t nData);
bool SteamAPI_ISteamUserStats_SetStatFloat (ISteamUserStats *self,
                                                            const char *pchName,
                                                            float fData);
uint32_t SteamAPI_ISteamUserStats_GetNumAchievements (ISteamUserStats *self);
const char *SteamAPI_ISteamUserStats_GetAchievementName (ISteamUserStats *self,
                                                                          uint32_t iAchievement);

/* ISteamRemoteStorage functions (cloud saves) */
bool SteamAPI_ISteamRemoteStorage_FileWrite (ISteamRemoteStorage *self,
                                                             const char *pchFile,
                                                             const void *pvData,
                                                             int32_t cubData);
int32_t SteamAPI_ISteamRemoteStorage_FileRead (ISteamRemoteStorage *self,
                                                                const char *pchFile,
                                                                void *pvData,
                                                                int32_t cubDataToRead);
bool SteamAPI_ISteamRemoteStorage_FileDelete (ISteamRemoteStorage *self,
                                                              const char *pchFile);
bool SteamAPI_ISteamRemoteStorage_FileExists (ISteamRemoteStorage *self,
                                                              const char *pchFile);
int32_t SteamAPI_ISteamRemoteStorage_GetFileSize (ISteamRemoteStorage *self,
                                                                   const char *pchFile);
int32_t SteamAPI_ISteamRemoteStorage_GetFileCount (ISteamRemoteStorage *self);
const char *SteamAPI_ISteamRemoteStorage_GetFileNameAndSize (ISteamRemoteStorage *self,
                                                                              int iFile,
                                                                              int32_t *pnFileSizeInBytes);
bool SteamAPI_ISteamRemoteStorage_IsCloudEnabledForAccount (ISteamRemoteStorage *self);
bool SteamAPI_ISteamRemoteStorage_IsCloudEnabledForApp (ISteamRemoteStorage *self);

/* Interface accessor for UGC */
ISteamUGC *SteamAPI_SteamUGC_v021 (void);

/* ISteamUGC functions (Workshop) */
UGCQueryHandle_t SteamAPI_ISteamUGC_CreateQueryUserUGCRequest (
    ISteamUGC *self,
    uint32_t unAccountID,
    int eListType,
    int eMatchingUGCType,
    int eSortOrder,
    AppId_t nCreatorAppID,
    AppId_t nConsumerAppID,
    uint32_t unPage);

UGCQueryHandle_t SteamAPI_ISteamUGC_CreateQueryAllUGCRequestPage (
    ISteamUGC *self,
    int eQueryType,
    int eMatchingUGCType,
    AppId_t nCreatorAppID,
    AppId_t nConsumerAppID,
    uint32_t unPage);

bool SteamAPI_ISteamUGC_SetSearchText (ISteamUGC *self,
                                                       UGCQueryHandle_t handle,
                                                       const char *pSearchText);

bool SteamAPI_ISteamUGC_AddRequiredTag (ISteamUGC *self,
                                                        UGCQueryHandle_t handle,
                                                        const char *pTagName);

bool SteamAPI_ISteamUGC_AddExcludedTag (ISteamUGC *self,
                                                        UGCQueryHandle_t handle,
                                                        const char *pTagName);

SteamAPICall_t SteamAPI_ISteamUGC_SendQueryUGCRequest (ISteamUGC *self,
                                                                        UGCQueryHandle_t handle);

bool SteamAPI_ISteamUGC_GetQueryUGCResult (ISteamUGC *self,
                                                           UGCQueryHandle_t handle,
                                                           uint32_t index,
                                                           SteamUGCDetails_t *pDetails);

uint32_t SteamAPI_ISteamUGC_GetQueryUGCNumTags (ISteamUGC *self,
                                                                 UGCQueryHandle_t handle,
                                                                 uint32_t index);

bool SteamAPI_ISteamUGC_GetQueryUGCTag (ISteamUGC *self,
                                                        UGCQueryHandle_t handle,
                                                        uint32_t index,
                                                        uint32_t tagIndex,
                                                        char *pchValue,
                                                        uint32_t cchValueSize);

bool SteamAPI_ISteamUGC_ReleaseQueryUGCRequest (ISteamUGC *self,
                                                                 UGCQueryHandle_t handle);

uint32_t SteamAPI_ISteamUGC_GetSubscribedItems (ISteamUGC *self,
                                                                 PublishedFileId_t *pvecPublishedFileID,
                                                                 uint32_t cMaxEntries);

uint32_t SteamAPI_ISteamUGC_GetNumSubscribedItems (ISteamUGC *self);

uint32_t SteamAPI_ISteamUGC_GetItemState (ISteamUGC *self,
                                                          PublishedFileId_t nPublishedFileID);

bool SteamAPI_ISteamUGC_GetItemInstallInfo (ISteamUGC *self,
                                                            PublishedFileId_t nPublishedFileID,
                                                            uint64_t *punSizeOnDisk,
                                                            char *pchFolder,
                                                            uint32_t cchFolderSize,
                                                            uint32_t *punTimeStamp);

bool SteamAPI_ISteamUGC_GetItemDownloadInfo (ISteamUGC *self,
                                                              PublishedFileId_t nPublishedFileID,
                                                              uint64_t *punBytesDownloaded,
                                                              uint64_t *punBytesTotal);

bool SteamAPI_ISteamUGC_DownloadItem (ISteamUGC *self,
                                                       PublishedFileId_t nPublishedFileID,
                                                       bool bHighPriority);

SteamAPICall_t SteamAPI_ISteamUGC_SubscribeItem (ISteamUGC *self,
                                                                  PublishedFileId_t nPublishedFileID);

SteamAPICall_t SteamAPI_ISteamUGC_UnsubscribeItem (ISteamUGC *self,
                                                                    PublishedFileId_t nPublishedFileID);

UGCUpdateHandle_t SteamAPI_ISteamUGC_StartItemUpdate (ISteamUGC *self,
                                                                       AppId_t nConsumerAppID,
                                                                       PublishedFileId_t nPublishedFileID);

bool SteamAPI_ISteamUGC_SetItemTitle (ISteamUGC *self,
                                                       UGCUpdateHandle_t handle,
                                                       const char *pchTitle);

bool SteamAPI_ISteamUGC_SetItemDescription (ISteamUGC *self,
                                                             UGCUpdateHandle_t handle,
                                                             const char *pchDescription);

bool SteamAPI_ISteamUGC_SetItemVisibility (ISteamUGC *self,
                                                            UGCUpdateHandle_t handle,
                                                            int eVisibility);

bool SteamAPI_ISteamUGC_SetItemTags (ISteamUGC *self,
                                                      UGCUpdateHandle_t handle,
                                                      const void *pTags);

bool SteamAPI_ISteamUGC_SetItemContent (ISteamUGC *self,
                                                         UGCUpdateHandle_t handle,
                                                         const char *pszContentFolder);

bool SteamAPI_ISteamUGC_SetItemPreview (ISteamUGC *self,
                                                         UGCUpdateHandle_t handle,
                                                         const char *pszPreviewFile);

SteamAPICall_t SteamAPI_ISteamUGC_SubmitItemUpdate (ISteamUGC *self,
                                                                     UGCUpdateHandle_t handle,
                                                                     const char *pchChangeNote);

int SteamAPI_ISteamUGC_GetItemUpdateProgress (ISteamUGC *self,
                                                               UGCUpdateHandle_t handle,
                                                               uint64_t *punBytesProcessed,
                                                               uint64_t *punBytesTotal);

SteamAPICall_t SteamAPI_ISteamUGC_CreateItem (ISteamUGC *self,
                                                               AppId_t nConsumerAppID,
                                                               int eFileType);

SteamAPICall_t SteamAPI_ISteamUGC_DeleteItem (ISteamUGC *self,
                                                               PublishedFileId_t nPublishedFileID);

/*
 * ISteamInput (Steam Input), the parts LrgSteamInput uses.  The flat API
 * of the SDK's isteaminput.h, interface version 007 (SDK 1.65).
 */

/* a controller handle; 0 is "none" */
typedef uint64_t InputHandle_t;

/* the most controllers GetConnectedControllers reports */
#define LRG_STEAM_INPUT_MAX_COUNT (16)

/* ESteamInputType: the kind of a connected controller (append-only) */
typedef enum
{
    k_ESteamInputType_Unknown              = 0,
    k_ESteamInputType_SteamController      = 1,
    k_ESteamInputType_XBox360Controller    = 2,
    k_ESteamInputType_XBoxOneController    = 3,
    k_ESteamInputType_GenericGamepad       = 4,
    k_ESteamInputType_PS4Controller        = 5,
    k_ESteamInputType_AppleMFiController   = 6,
    k_ESteamInputType_AndroidController    = 7,
    k_ESteamInputType_SwitchJoyConPair     = 8,
    k_ESteamInputType_SwitchJoyConSingle   = 9,
    k_ESteamInputType_SwitchProController  = 10,
    k_ESteamInputType_MobileTouch          = 11,
    k_ESteamInputType_PS3Controller        = 12,
    k_ESteamInputType_PS5Controller        = 13,
    k_ESteamInputType_SteamDeckController  = 14,
    k_ESteamInputType_SteamOSHandheld      = 15,   /* SDK 1.65 */
    k_ESteamInputType_Switch2ProController = 16,   /* SDK 1.65 */
    k_ESteamInputType_SteamController2026  = 17,   /* SDK 1.65 */
    k_ESteamInputType_SteamFrameControllerPair = 18
} ESteamInputType;

/*
 * InputMotionData_t (packed to 1 in the SDK; all floats, so the layout is
 * the same).  Acceleration: -SHRT_MAX..SHRT_MAX is -2..2 g.  Angular
 * velocity: -SHRT_MAX..SHRT_MAX is -2000..2000 degrees per second.  Axes:
 * X toward the controller's right, Y toward its front (charging port),
 * Z toward the sticks; rotVelX pitch, rotVelY roll, rotVelZ yaw.
 */
typedef struct
{
    float rotQuatX;
    float rotQuatY;
    float rotQuatZ;
    float rotQuatW;
    float posAccelX;
    float posAccelY;
    float posAccelZ;
    float rotVelX;
    float rotVelY;
    float rotVelZ;
} InputMotionData_t;

ISteamInput *SteamAPI_SteamInput_v007 (void);
bool SteamAPI_ISteamInput_Init (ISteamInput *self,
                                                bool bExplicitlyCallRunFrame);
bool SteamAPI_ISteamInput_Shutdown (ISteamInput *self);
int SteamAPI_ISteamInput_GetConnectedControllers (ISteamInput   *self,
                                                                  InputHandle_t *handlesOut);
ESteamInputType SteamAPI_ISteamInput_GetInputTypeForHandle (ISteamInput   *self,
                                                                            InputHandle_t  inputHandle);
InputHandle_t SteamAPI_ISteamInput_GetControllerForGamepadIndex (ISteamInput *self,
                                                                                 int          nIndex);
InputMotionData_t SteamAPI_ISteamInput_GetMotionData (ISteamInput   *self,
                                                                      InputHandle_t  inputHandle);
void SteamAPI_ISteamInput_TriggerVibration (ISteamInput    *self,
                                                            InputHandle_t   inputHandle,
                                                            unsigned short  usLeftSpeed,
                                                            unsigned short  usRightSpeed);

/* In-Game Actions: handles, and the action data (packed to 1 byte in the
 * SDK: the analog data is 13 bytes, so the pack must match) */
typedef uint64_t InputActionSetHandle_t;
typedef uint64_t InputDigitalActionHandle_t;
typedef uint64_t InputAnalogActionHandle_t;

#define LRG_STEAM_INPUT_HANDLE_ALL_CONTROLLERS (UINT64_MAX)

#pragma pack(push, 1)
typedef struct
{
    int   eMode;       /* EInputSourceMode */
    float x;
    float y;
    bool  bActive;
} InputAnalogActionData_t;

typedef struct
{
    bool bState;
    bool bActive;
} InputDigitalActionData_t;
#pragma pack(pop)

bool SteamAPI_ISteamInput_SetInputActionManifestFilePath (ISteamInput *self,
                                                          const char  *pchInputActionManifestAbsolutePath);
InputActionSetHandle_t SteamAPI_ISteamInput_GetActionSetHandle (ISteamInput *self,
                                                                const char  *pszActionSetName);
void SteamAPI_ISteamInput_ActivateActionSet (ISteamInput            *self,
                                             InputHandle_t           inputHandle,
                                             InputActionSetHandle_t  actionSetHandle);
InputDigitalActionHandle_t SteamAPI_ISteamInput_GetDigitalActionHandle (ISteamInput *self,
                                                                        const char  *pszActionName);
InputDigitalActionData_t SteamAPI_ISteamInput_GetDigitalActionData (ISteamInput                *self,
                                                                    InputHandle_t               inputHandle,
                                                                    InputDigitalActionHandle_t  digitalActionHandle);
InputAnalogActionHandle_t SteamAPI_ISteamInput_GetAnalogActionHandle (ISteamInput *self,
                                                                      const char  *pszActionName);
InputAnalogActionData_t SteamAPI_ISteamInput_GetAnalogActionData (ISteamInput               *self,
                                                                  InputHandle_t              inputHandle,
                                                                  InputAnalogActionHandle_t  analogActionHandle);

#endif /* LRG_ENABLE_STEAM */

G_END_DECLS

#endif /* LRG_STEAM_TYPES_H */
