/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef LANSYRA_GUARD_NFT_H
#define LANSYRA_GUARD_NFT_H
#include "runtime.h"

#define GUARD_TABLE "lansyra_guard"
#define GUARD_OWNER_PREFIX "lansyra-guard:"

bool guard_nft_owner_valid(const char *);
bool guard_nft_available(const RuntimeRunner *,Error *);
bool guard_nft_claim(const RuntimeRunner *,const char *owner,Error *);
bool guard_nft_verify(const RuntimeRunner *,const char *owner,Error *);
/* Absent is success; a foreign or uninspectable table is never deleted. */
bool guard_nft_remove(const RuntimeRunner *,const char *owner,Error *);
#endif
