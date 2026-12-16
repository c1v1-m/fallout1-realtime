#ifndef FALLOUT_GAME_PARTY_H_
#define FALLOUT_GAME_PARTY_H_

#include "game/object_types.h"
#include "plib/db/db.h"

namespace fallout {

int partyMemberAdd(Object* object);
int partyMemberRemove(Object* object);
int partyMemberPrepSave();
int partyMemberUnPrepSave();
int partyMemberSave(DB_FILE* stream);
int partyMemberPrepLoad();
int partyMemberRecoverLoad();
int partyMemberLoad(DB_FILE* stream);
void partyMemberClear();
int partyMemberSyncPosition();
int partyMemberRestingHeal(int a1);
Object* partyMemberFindObjFromPid(int pid);
bool isPartyMember(Object* object);
// The party members other than the dude, into out[] (at most max). Returns how many (squad orders, combat_rt.cc).
int partyMemberObjects(Object** out, int max);
int getPartyMemberCount();
// The companions (the dude left out), at most `max`; returns how many.
int partyMemberCompanions(Object** out, int max);
int partyMemberPrepItemSaveAll();

// Every companion, whole, in SAVE.DAT; one the loaded map lacks is put back (party.cc).
int partyMemberBackupWrite(DB_FILE* stream);
int partyMemberBackupRead(DB_FILE* stream, int length);
int partyMemberLoadUnresolved();

} // namespace fallout

#endif /* FALLOUT_GAME_PARTY_H_ */
