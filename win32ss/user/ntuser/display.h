#pragma once

extern BOOL gbBaseVideo;

NTSTATUS
NTAPI
InitVideo(VOID);

VOID
NTAPI
UserSeedDesktopMode(PDEVMODEW pdm);

#ifdef NT6_WDDM_LIBERNT
/* Set to have the raw input thread look at the monitors again */
extern PKEVENT gpDisplayChangeEvent;

VOID
NTAPI
UserQueueDisplayConfigurationUpdate(VOID);

VOID
NTAPI
co_UserProcessDisplayConfigurationUpdate(VOID);
#endif
