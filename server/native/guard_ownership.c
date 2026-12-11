/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "guard_ownership.h"
#include "guard_state.h"
#include "network_config.h"

static GuardChange decision(bool before,bool after,bool restore) {
    if(!restore) return !before ? GUARD_CONFLICT : after ? GUARD_KEEP : GUARD_REPLACE;
    return before ? GUARD_KEEP : after ? GUARD_REPLACE : GUARD_PRESERVE;
}
static File journal_file(J *value) {
    const char *text=string_value(value);
    return (File){.data=(char *)text,.length=text ? (size_t)json_object_get_string_len(value) : 0,.exists=text!=NULL};
}
GuardChange guard_file_change(const File *current,J *record,bool restore,File *replacement) {
    File before=journal_file(member(record,"before")),after=journal_file(member(record,"after"));
    *replacement=(File){0};
    if(!after.exists || (!before.exists && (!json_object_is_type(member(record,"before"),json_type_boolean) || flag(record,"before")))) return GUARD_CONFLICT;
    GuardChange change=decision(file_equal(current,&before),file_equal(current,&after),restore);
    if(change==GUARD_REPLACE) *replacement=restore ? before : after;
    return change;
}
static J *opt_or_section(J *value) { return json_object_is_type(value,json_type_boolean) ? NULL : value; }
static bool owned_include(const char *package,const char *id,J *row,J *expected) {
    return str_eq(package,"firewall") && str_eq(id,"lansyra_guard") && field_eq(expected,".type","include") &&
        field_eq(expected,"path",GUARD_RULE_FILE) && field_eq(row,".type","include") && field_eq(row,"path",GUARD_RULE_FILE);
}
bool guard_merge_config(Config *config,J *state,const char *package,bool restore,size_t *changed,size_t *preserved,Error *error) {
    *changed=0; *preserved=0;
    if(!guard_state_validate(state,error)) return false;
    J *raw=member(member(state,"before"),package);
    if(!raw) return fail(error,"guard_state_invalid");
    Config original={0}; File source=journal_file(raw);
    bool ok=config_open(&original,error) && config_import(&original,package,&source,error);
    J *ops=member(state,"ops"); size_t count=json_object_array_length(ops);
    for(size_t offset=0;ok && offset<count;offset++) {
        J *op=json_object_array_get_idx(ops,restore ? count-1-offset : offset);
        if(!field_eq(op,"package",package)) continue;
        const char *id=string_value(member(op,"id")),*key=string_value(member(op,"key"));
        J *before=opt_or_section(member(op,"before")),*after=opt_or_section(member(op,"after")),*prior=config_section(&original,package,id);
        bool proved=key ? prior && json_object_equal(member(prior,key),before) : section_equal(prior,before);
        if(!proved) { json_object_put(prior); ok=fail(error,"guard_state_invalid"); break; }
        J *row=config_section(config,package,id);
        if(restore && config_anonymous(&original,package,id)) {
            /* cfgXXXX is derived from the section's position and contents;
             * it cannot identify ownership in an independently edited file.
             * The file stage handles the exact applied snapshot separately. */
            if(!config_anonymous(config,package,id) || !section_equal(row,prior)) (*preserved)++;
            json_object_put(row); json_object_put(prior); continue;
        }
        bool same_before,same_after;
        if(key) {
            bool same_section=field_eq(row,".type",string_value(member(prior,".type")));
            J *value=member(row,key);
            same_before=(same_section || (!row && !before)) && json_object_equal(value,before);
            same_after=same_section && json_object_equal(value,after);
        } else {
            same_before=section_equal(row,before);
            same_after=section_equal(row,after) || (restore && !before && owned_include(package,id,row,after));
        }
        GuardChange change=decision(same_before,same_after,restore); json_object_put(row); json_object_put(prior);
        if(change==GUARD_CONFLICT) ok=fail(error,"stale_revision");
        else if(change==GUARD_PRESERVE) (*preserved)++;
        else if(change==GUARD_REPLACE) {
            J *value=restore ? before : after;
            ok=key ? config_set(config,package,id,key,value,error) : config_replace(config,package,id,value,error);
            if(ok) (*changed)++;
        }
    }
    config_close(&original); return ok;
}
