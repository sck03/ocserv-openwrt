/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "system.h"
#include <string.h>

bool file_json_write(const char *path,J *value,size_t limit,Error *error) {
    const char *data=json_object_to_json_string_ext(value,JSON_C_TO_STRING_PLAIN);
    return data ? file_write(path,data,strlen(data),limit,error) : fail(error,"internal_error");
}
J *file_json_read(const char *path,size_t limit,Error *error) {
    File source={0}; if(!file_read(path,limit,&source,error) || !source.exists) return NULL;
    J *result=parse_json(source.data,source.length,false,error); file_free(&source); return result;
}
