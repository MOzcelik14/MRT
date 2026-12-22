#include "builtin.h"
#include "array.h"
#include "map.h"
#include "interpreter.h"
#include <math.h>
#include <time.h>

static Value builtin_typeof(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "typeOf() takes exactly 1 argument (%zu given)", arg_count);
        return value_none();
    }
    return value_string_from_cstr(value_type_name(args[0]));
}

static Value builtin_len(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "length() takes exactly 1 argument (%zu given)", arg_count);
        return value_none();
    }

    if (args[0].type == VAL_STRING) {
        return value_int((int64_t)args[0].as.string_val->length);
    } else if (args[0].type == VAL_ARRAY) {
        return value_int((int64_t)args[0].as.array_val->count);
    } else if (args[0].type == VAL_MAP) {
        return value_int((int64_t)args[0].as.map_val->count);
    }

    *had_error = true;
    mrt_report_error(interp->filename, interp->source, 0, 0,
                     ERR_TYPE, "length() expects string, array, or map argument, got %s",
                     value_type_name(args[0]));
    return value_none();
}

static Value builtin_str(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "toText() takes exactly 1 argument (%zu given)", arg_count);
        return value_none();
    }

    char *s = value_to_string(args[0]);
    Value val = value_string_from_cstr(s);
    mrt_free(s);
    return val;
}

static Value builtin_clock(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)arg_count;
    (void)args;
    (void)interp;
    (void)had_error;
    return value_float((double)clock() / CLOCKS_PER_SEC);
}

static char *read_line_from_stream(FILE *stream) {
    size_t capacity = 128;
    size_t len = 0;
    char *buffer = (char *)mrt_malloc(capacity);

    while (fgets(buffer + len, (int)(capacity - len), stream)) {
        len += strlen(buffer + len);
        if (len > 0 && buffer[len - 1] == '\n') {
            break;
        }
        if (capacity - len <= 1) {
            capacity *= 2;
            buffer = (char *)mrt_realloc(buffer, capacity);
        }
    }

    if (len == 0) {
        mrt_free(buffer);
        return NULL;
    }

    if (len > 0 && buffer[len - 1] == '\n') {
        buffer[--len] = '\0';
    }
    if (len > 0 && buffer[len - 1] == '\r') {
        buffer[--len] = '\0';
    }

    return buffer;
}

static Value builtin_read(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count > 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "read() takes at most 1 argument (%zu given)", arg_count);
        return value_none();
    }

    if (arg_count == 1) {
        char *prompt = value_to_string(args[0]);
        fputs(prompt, stdout);
        fflush(stdout);
        mrt_free(prompt);
    }

    char *line = read_line_from_stream(stdin);
    if (!line) {
        return value_none();
    }

    size_t len = strlen(line);
    return value_string_from_buffer(line, len);
}

static Value builtin_to_number(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "number() takes exactly 1 argument (%zu given)", arg_count);
        return value_none();
    }

    Value arg = args[0];
    if (arg.type == VAL_INT) {
        return arg;
    }
    if (arg.type == VAL_FLOAT) {
        return arg;
    }
    if (arg.type == VAL_BOOL) {
        return value_int(arg.as.bool_val ? 1 : 0);
    }
    if (arg.type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "number() expects string, integer, float, or boolean, got %s",
                         value_type_name(arg));
        return value_none();
    }

    const char *str = arg.as.string_val->chars;
    while (isspace((unsigned char)*str)) str++;

    if (*str == '\0') {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "number() cannot convert empty string to number");
        return value_none();
    }

    bool has_dot_or_exp = false;
    for (const char *p = str; *p; p++) {
        if (*p == '.' || *p == 'e' || *p == 'E') {
            has_dot_or_exp = true;
            break;
        }
    }

    char *endptr = NULL;
    if (has_dot_or_exp) {
        double d = strtod(str, &endptr);
        while (isspace((unsigned char)*endptr)) endptr++;
        if (*endptr != '\0' || endptr == str) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_TYPE, "number() cannot convert '%s' to number", arg.as.string_val->chars);
            return value_none();
        }
        return value_float(d);
    } else {
        int64_t n = strtoll(str, &endptr, 10);
        while (isspace((unsigned char)*endptr)) endptr++;
        if (*endptr != '\0' || endptr == str) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_TYPE, "number() cannot convert '%s' to number", arg.as.string_val->chars);
            return value_none();
        }
        return value_int(n);
    }
}

static Value builtin_append(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 2) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "append() takes exactly 2 arguments (%zu given)", arg_count);
        return value_none();
    }

    if (args[0].type != VAL_ARRAY) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "append() expects array as first argument, got %s",
                         value_type_name(args[0]));
        return value_none();
    }

    mrt_array_push(args[0].as.array_val, args[1]);
    return value_copy(args[0]);
}

static Value builtin_remove(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 2) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "remove() takes exactly 2 arguments (%zu given)", arg_count);
        return value_none();
    }

    if (args[0].type == VAL_ARRAY) {
        if (args[1].type != VAL_INT) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_TYPE, "remove() from array expects integer index, got %s",
                             value_type_name(args[1]));
            return value_none();
        }
        int64_t idx = args[1].as.int_val;
        MrtArray *arr = args[0].as.array_val;
        if (idx < 0 || (size_t)idx >= arr->count) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_RUNTIME, "array index %ld out of bounds (length %zu)", (long)idx, arr->count);
            return value_none();
        }
        Value removed;
        mrt_array_remove_at(arr, (size_t)idx, &removed);
        return removed;
    } else if (args[0].type == VAL_MAP) {
        if (args[1].type != VAL_STRING) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_TYPE, "remove() from map expects string key, got %s",
                             value_type_name(args[1]));
            return value_none();
        }
        MrtMap *map = args[0].as.map_val;
        Value removed;
        if (!mrt_map_remove(map, args[1].as.string_val->chars, &removed)) {
            return value_none();
        }
        return removed;
    }

    *had_error = true;
    mrt_report_error(interp->filename, interp->source, 0, 0,
                     ERR_TYPE, "remove() expects array or map as first argument, got %s",
                     value_type_name(args[0]));
    return value_none();
}

static Value builtin_contains(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 2) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "contains() takes exactly 2 arguments (%zu given)", arg_count);
        return value_none();
    }

    if (args[0].type == VAL_ARRAY) {
        MrtArray *arr = args[0].as.array_val;
        for (size_t i = 0; i < arr->count; i++) {
            if (value_equal(arr->elements[i], args[1])) {
                return value_bool(true);
            }
        }
        return value_bool(false);
    } else if (args[0].type == VAL_MAP) {
        if (args[1].type != VAL_STRING) {
            return value_bool(false);
        }
        return value_bool(mrt_map_has(args[0].as.map_val, args[1].as.string_val->chars));
    } else if (args[0].type == VAL_STRING) {
        if (args[1].type != VAL_STRING) {
            return value_bool(false);
        }
        return value_bool(strstr(args[0].as.string_val->chars, args[1].as.string_val->chars) != NULL);
    }

    *had_error = true;
    mrt_report_error(interp->filename, interp->source, 0, 0,
                     ERR_TYPE, "contains() expects array, map, or string, got %s",
                     value_type_name(args[0]));
    return value_none();
}

static Value builtin_keys(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "keys() takes exactly 1 argument (%zu given)", arg_count);
        return value_none();
    }

    if (args[0].type != VAL_MAP) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "keys() expects map argument, got %s",
                         value_type_name(args[0]));
        return value_none();
    }

    MrtMap *map = args[0].as.map_val;
    MrtArray *arr = mrt_array_with_capacity(map->count);
    for (size_t i = 0; i < map->count; i++) {
        Value k = value_string_from_cstr(map->entries[i].key);
        mrt_array_push(arr, k);
        value_release(k);
    }
    return value_array(arr);
}

static Value builtin_values(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "values() takes exactly 1 argument (%zu given)", arg_count);
        return value_none();
    }

    if (args[0].type != VAL_MAP) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "values() expects map argument, got %s",
                         value_type_name(args[0]));
        return value_none();
    }

    MrtMap *map = args[0].as.map_val;
    MrtArray *arr = mrt_array_with_capacity(map->count);
    for (size_t i = 0; i < map->count; i++) {
        mrt_array_push(arr, map->entries[i].value);
    }
    return value_array(arr);
}

static Value builtin_range(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    (void)interp;
    if (arg_count < 1 || arg_count > 3) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "range() takes 1 to 3 arguments (%zu given)", arg_count);
        return value_none();
    }

    int64_t start = 0;
    int64_t end = 0;
    int64_t step = 1;

    if (arg_count == 1) {
        if (args[0].type != VAL_INT) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_TYPE, "range() argument must be integer");
            return value_none();
        }
        end = args[0].as.int_val;
    } else if (arg_count >= 2) {
        if (args[0].type != VAL_INT || args[1].type != VAL_INT) {
            *had_error = true;
            mrt_report_error(interp->filename, interp->source, 0, 0,
                             ERR_TYPE, "range() arguments must be integers");
            return value_none();
        }
        start = args[0].as.int_val;
        end = args[1].as.int_val;
        if (arg_count == 3) {
            if (args[2].type != VAL_INT || args[2].as.int_val == 0) {
                *had_error = true;
                mrt_report_error(interp->filename, interp->source, 0, 0,
                                 ERR_TYPE, "range() step must be a non-zero integer");
                return value_none();
            }
            step = args[2].as.int_val;
        }
    }

    size_t count = 0;
    if (step > 0 && start < end) {
        count = (size_t)((end - start + step - 1) / step);
    } else if (step < 0 && start > end) {
        count = (size_t)((start - end + (-step) - 1) / (-step));
    }

    MrtArray *arr = mrt_array_with_capacity(count);
    if (step > 0) {
        for (int64_t v = start; v < end; v += step) {
            Value iv = value_int(v);
            mrt_array_push(arr, iv);
        }
    } else {
        for (int64_t v = start; v > end; v += step) {
            Value iv = value_int(v);
            mrt_array_push(arr, iv);
        }
    }
    return value_array(arr);
}

static Value builtin_assert(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count < 1 || arg_count > 2) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "assert() takes 1 or 2 arguments (%zu given)", arg_count);
        return value_none();
    }

    if (!value_is_truthy(args[0])) {
        *had_error = true;
        char *msg = NULL;
        if (arg_count == 2) {
            msg = value_to_string(args[1]);
        } else {
            msg = mrt_strdup("assertion failed");
        }
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "%s", msg);
        mrt_free(msg);
        return value_none();
    }

    return value_bool(true);
}

static bool builtin_get_double(Value v, double *out) {
    if (v.type == VAL_INT) {
        *out = (double)v.as.int_val;
        return true;
    }
    if (v.type == VAL_FLOAT) {
        *out = v.as.float_val;
        return true;
    }
    return false;
}

static Value builtin_read_file(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "readFile() expects 1 string argument (path)");
        return value_none();
    }

    FILE *f = fopen(args[0].as.string_val->chars, "rb");
    if (!f) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "could not open file '%s' for reading",
                         args[0].as.string_val->chars);
        return value_none();
    }

    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "could not seek file '%s'",
                         args[0].as.string_val->chars);
        return value_none();
    }
    long size = ftell(f);
    rewind(f);
    if (size < 0) {
        fclose(f);
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "could not determine size of file '%s'",
                         args[0].as.string_val->chars);
        return value_none();
    }

    char *buf = (char *)mrt_malloc((size_t)size + 1);
    size_t nread = fread(buf, 1, (size_t)size, f);
    buf[nread] = '\0';
    fclose(f);
    return value_string_from_buffer(buf, nread);
}

static Value builtin_write_file_mode(size_t arg_count, Value *args, struct Interpreter *interp,
                                     bool *had_error, const char *mode, const char *fn_name) {
    if (arg_count != 2 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "%s() expects (string path, value content)", fn_name);
        return value_none();
    }

    FILE *f = fopen(args[0].as.string_val->chars, mode);
    if (!f) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "could not open file '%s' for writing",
                         args[0].as.string_val->chars);
        return value_none();
    }

    char *text = (args[1].type == VAL_STRING)
                     ? mrt_strndup(args[1].as.string_val->chars, args[1].as.string_val->length)
                     : value_to_string(args[1]);
    size_t len = (args[1].type == VAL_STRING) ? args[1].as.string_val->length : strlen(text);
    size_t written = fwrite(text, 1, len, f);
    mrt_free(text);
    fclose(f);

    if (written != len) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "failed to write full content to '%s'",
                         args[0].as.string_val->chars);
        return value_none();
    }

    return value_bool(true);
}

static Value builtin_write_file(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    return builtin_write_file_mode(arg_count, args, interp, had_error, "wb", "writeFile");
}

static Value builtin_append_file(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    return builtin_write_file_mode(arg_count, args, interp, had_error, "ab", "appendFile");
}

static Value builtin_file_exists(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "fileExists() expects 1 string argument");
        return value_none();
    }
    FILE *f = fopen(args[0].as.string_val->chars, "rb");
    if (f) {
        fclose(f);
        return value_bool(true);
    }
    return value_bool(false);
}

static Value builtin_upper(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "upper() expects 1 string argument");
        return value_none();
    }
    size_t len = args[0].as.string_val->length;
    char *buf = (char *)mrt_malloc(len + 1);
    for (size_t i = 0; i < len; i++) {
        buf[i] = (char)toupper((unsigned char)args[0].as.string_val->chars[i]);
    }
    buf[len] = '\0';
    return value_string_from_buffer(buf, len);
}

static Value builtin_lower(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "lower() expects 1 string argument");
        return value_none();
    }
    size_t len = args[0].as.string_val->length;
    char *buf = (char *)mrt_malloc(len + 1);
    for (size_t i = 0; i < len; i++) {
        buf[i] = (char)tolower((unsigned char)args[0].as.string_val->chars[i]);
    }
    buf[len] = '\0';
    return value_string_from_buffer(buf, len);
}

static Value builtin_trim(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1 || args[0].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "trim() expects 1 string argument");
        return value_none();
    }
    const char *s = args[0].as.string_val->chars;
    size_t start = 0;
    size_t end = args[0].as.string_val->length;
    while (start < end && isspace((unsigned char)s[start])) start++;
    while (end > start && isspace((unsigned char)s[end - 1])) end--;
    size_t len = end - start;
    char *buf = (char *)mrt_malloc(len + 1);
    if (len > 0) memcpy(buf, s + start, len);
    buf[len] = '\0';
    return value_string_from_buffer(buf, len);
}

static Value builtin_split(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "split() expects (string text, string delimiter)");
        return value_none();
    }

    const char *str = args[0].as.string_val->chars;
    size_t str_len = args[0].as.string_val->length;
    const char *delim = args[1].as.string_val->chars;
    size_t delim_len = args[1].as.string_val->length;

    MrtArray *arr = mrt_array_new();
    if (delim_len == 0) {
        for (size_t i = 0; i < str_len; i++) {
            char ch[2] = {str[i], '\0'};
            Value part = value_string_from_cstr(ch);
            mrt_array_push(arr, part);
            value_release(part);
        }
        return value_array(arr);
    }

    const char *cur = str;
    const char *end = str + str_len;
    while (cur <= end) {
        const char *found = strstr(cur, delim);
        if (!found) {
            size_t part_len = (size_t)(end - cur);
            Value part = value_string_from_buffer(mrt_strndup(cur, part_len), part_len);
            mrt_array_push(arr, part);
            value_release(part);
            break;
        }
        size_t part_len = (size_t)(found - cur);
        Value part = value_string_from_buffer(mrt_strndup(cur, part_len), part_len);
        mrt_array_push(arr, part);
        value_release(part);
        cur = found + delim_len;
    }

    return value_array(arr);
}

static Value builtin_join(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 2 || args[0].type != VAL_ARRAY || args[1].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "join() expects (array items, string separator)");
        return value_none();
    }

    MrtArray *arr = args[0].as.array_val;
    const char *sep = args[1].as.string_val->chars;
    size_t sep_len = args[1].as.string_val->length;

    size_t cap = 64;
    size_t len = 0;
    char *buf = (char *)mrt_malloc(cap);
    buf[0] = '\0';

    for (size_t i = 0; i < arr->count; i++) {
        if (i > 0 && sep_len > 0) {
            while (len + sep_len + 1 > cap) {
                cap *= 2;
                buf = (char *)mrt_realloc(buf, cap);
            }
            memcpy(buf + len, sep, sep_len);
            len += sep_len;
        }
        char *part = value_to_string(arr->elements[i]);
        size_t part_len = strlen(part);
        while (len + part_len + 1 > cap) {
            cap *= 2;
            buf = (char *)mrt_realloc(buf, cap);
        }
        memcpy(buf + len, part, part_len);
        len += part_len;
        mrt_free(part);
    }
    buf[len] = '\0';
    return value_string_from_buffer(buf, len);
}

static Value builtin_replace(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 3 || args[0].type != VAL_STRING || args[1].type != VAL_STRING ||
        args[2].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "replace() expects (string text, string old, string new)");
        return value_none();
    }

    const char *src = args[0].as.string_val->chars;
    size_t src_len = args[0].as.string_val->length;
    const char *old_s = args[1].as.string_val->chars;
    size_t old_len = args[1].as.string_val->length;
    const char *new_s = args[2].as.string_val->chars;
    size_t new_len = args[2].as.string_val->length;

    if (old_len == 0) {
        return value_copy(args[0]);
    }

    size_t cap = src_len + 32;
    size_t len = 0;
    char *buf = (char *)mrt_malloc(cap);

    const char *cur = src;
    const char *end = src + src_len;
    while (cur < end) {
        const char *found = strstr(cur, old_s);
        if (!found) {
            size_t rem = (size_t)(end - cur);
            while (len + rem + 1 > cap) {
                cap *= 2;
                buf = (char *)mrt_realloc(buf, cap);
            }
            memcpy(buf + len, cur, rem);
            len += rem;
            break;
        }
        size_t prefix_len = (size_t)(found - cur);
        while (len + prefix_len + new_len + 1 > cap) {
            cap *= 2;
            buf = (char *)mrt_realloc(buf, cap);
        }
        if (prefix_len > 0) memcpy(buf + len, cur, prefix_len);
        len += prefix_len;
        if (new_len > 0) memcpy(buf + len, new_s, new_len);
        len += new_len;
        cur = found + old_len;
    }
    buf[len] = '\0';
    return value_string_from_buffer(buf, len);
}

static Value builtin_starts_with(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "startsWith() expects (string text, string prefix)");
        return value_none();
    }
    if (args[1].as.string_val->length > args[0].as.string_val->length) {
        return value_bool(false);
    }
    return value_bool(memcmp(args[0].as.string_val->chars,
                             args[1].as.string_val->chars,
                             args[1].as.string_val->length) == 0);
}

static Value builtin_ends_with(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "endsWith() expects (string text, string suffix)");
        return value_none();
    }
    size_t s_len = args[0].as.string_val->length;
    size_t p_len = args[1].as.string_val->length;
    if (p_len > s_len) {
        return value_bool(false);
    }
    return value_bool(memcmp(args[0].as.string_val->chars + (s_len - p_len),
                             args[1].as.string_val->chars,
                             p_len) == 0);
}

static Value builtin_slice(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if ((arg_count != 2 && arg_count != 3) || args[1].type != VAL_INT ||
        (arg_count == 3 && args[2].type != VAL_INT)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "slice() expects (string|array, int start[, int end])");
        return value_none();
    }

    int64_t total = 0;
    if (args[0].type == VAL_STRING) {
        total = (int64_t)args[0].as.string_val->length;
    } else if (args[0].type == VAL_ARRAY) {
        total = (int64_t)args[0].as.array_val->count;
    } else {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "slice() expects string or array as first argument");
        return value_none();
    }

    int64_t start = args[1].as.int_val;
    int64_t end = (arg_count == 3) ? args[2].as.int_val : total;
    if (start < 0) start += total;
    if (end < 0) end += total;
    if (start < 0) start = 0;
    if (end > total) end = total;
    if (end < start) end = start;

    if (args[0].type == VAL_STRING) {
        size_t len = (size_t)(end - start);
        char *buf = mrt_strndup(args[0].as.string_val->chars + start, len);
        return value_string_from_buffer(buf, len);
    }

    MrtArray *res = mrt_array_new();
    for (int64_t i = start; i < end; i++) {
        mrt_array_push(res, args[0].as.array_val->elements[i]);
    }
    return value_array(res);
}

static Value builtin_pop(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1 || args[0].type != VAL_ARRAY) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "pop() expects 1 array argument");
        return value_none();
    }
    MrtArray *arr = args[0].as.array_val;
    if (arr->count == 0) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "pop() called on empty array");
        return value_none();
    }
    Value last = arr->elements[--arr->count];
    return last;
}

static Value builtin_abs(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    if (arg_count != 1) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "abs() expects 1 numeric argument");
        return value_none();
    }
    if (args[0].type == VAL_INT) {
        int64_t v = args[0].as.int_val;
        return value_int(v < 0 ? -v : v);
    }
    if (args[0].type == VAL_FLOAT) {
        return value_float(fabs(args[0].as.float_val));
    }
    *had_error = true;
    mrt_report_error(interp->filename, interp->source, 0, 0,
                     ERR_TYPE, "abs() expects numeric argument");
    return value_none();
}

static Value builtin_floor(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double v;
    if (arg_count != 1 || !builtin_get_double(args[0], &v)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "floor() expects 1 numeric argument");
        return value_none();
    }
    return value_int((int64_t)floor(v));
}

static Value builtin_ceil(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double v;
    if (arg_count != 1 || !builtin_get_double(args[0], &v)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "ceil() expects 1 numeric argument");
        return value_none();
    }
    return value_int((int64_t)ceil(v));
}

static Value builtin_round(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double v;
    if (arg_count != 1 || !builtin_get_double(args[0], &v)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "round() expects 1 numeric argument");
        return value_none();
    }
    return value_int((int64_t)round(v));
}

static Value builtin_sqrt(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double v;
    if (arg_count != 1 || !builtin_get_double(args[0], &v)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "sqrt() expects 1 numeric argument");
        return value_none();
    }
    if (v < 0) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_RUNTIME, "sqrt() domain error for negative number");
        return value_none();
    }
    return value_float(sqrt(v));
}

static Value builtin_pow(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double a, b;
    if (arg_count != 2 || !builtin_get_double(args[0], &a) || !builtin_get_double(args[1], &b)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "pow() expects 2 numeric arguments");
        return value_none();
    }
    double r = pow(a, b);
    if (args[0].type == VAL_INT && args[1].type == VAL_INT && args[1].as.int_val >= 0 &&
        r >= -9007199254740992.0 && r <= 9007199254740992.0) {
        return value_int((int64_t)r);
    }
    return value_float(r);
}

static Value builtin_min(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double a, b;
    if (arg_count != 2 || !builtin_get_double(args[0], &a) || !builtin_get_double(args[1], &b)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "min() expects 2 numeric arguments");
        return value_none();
    }
    return a <= b ? value_copy(args[0]) : value_copy(args[1]);
}

static Value builtin_max(size_t arg_count, Value *args, struct Interpreter *interp, bool *had_error) {
    double a, b;
    if (arg_count != 2 || !builtin_get_double(args[0], &a) || !builtin_get_double(args[1], &b)) {
        *had_error = true;
        mrt_report_error(interp->filename, interp->source, 0, 0,
                         ERR_TYPE, "max() expects 2 numeric arguments");
        return value_none();
    }
    return a >= b ? value_copy(args[0]) : value_copy(args[1]);
}

void builtin_register_all(Environment *env) {
    env_define(env, "typeOf", value_native_fn(builtin_typeof));
    env_define(env, "length", value_native_fn(builtin_len));
    env_define(env, "toText", value_native_fn(builtin_str));
    env_define(env, "clock", value_native_fn(builtin_clock));
    env_define(env, "read", value_native_fn(builtin_read));
    env_define(env, "number", value_native_fn(builtin_to_number));
    env_define(env, "toNumber", value_native_fn(builtin_to_number));
    env_define(env, "append", value_native_fn(builtin_append));
    env_define(env, "remove", value_native_fn(builtin_remove));
    env_define(env, "pop", value_native_fn(builtin_pop));
    env_define(env, "contains", value_native_fn(builtin_contains));
    env_define(env, "keys", value_native_fn(builtin_keys));
    env_define(env, "values", value_native_fn(builtin_values));
    env_define(env, "range", value_native_fn(builtin_range));
    env_define(env, "assert", value_native_fn(builtin_assert));

    /* File I/O */
    env_define(env, "readFile", value_native_fn(builtin_read_file));
    env_define(env, "writeFile", value_native_fn(builtin_write_file));
    env_define(env, "appendFile", value_native_fn(builtin_append_file));
    env_define(env, "fileExists", value_native_fn(builtin_file_exists));

    /* String & Sequence Helpers */
    env_define(env, "upper", value_native_fn(builtin_upper));
    env_define(env, "lower", value_native_fn(builtin_lower));
    env_define(env, "trim", value_native_fn(builtin_trim));
    env_define(env, "split", value_native_fn(builtin_split));
    env_define(env, "join", value_native_fn(builtin_join));
    env_define(env, "replace", value_native_fn(builtin_replace));
    env_define(env, "startsWith", value_native_fn(builtin_starts_with));
    env_define(env, "endsWith", value_native_fn(builtin_ends_with));
    env_define(env, "slice", value_native_fn(builtin_slice));

    /* Math Helpers */
    env_define(env, "abs", value_native_fn(builtin_abs));
    env_define(env, "floor", value_native_fn(builtin_floor));
    env_define(env, "ceil", value_native_fn(builtin_ceil));
    env_define(env, "round", value_native_fn(builtin_round));
    env_define(env, "sqrt", value_native_fn(builtin_sqrt));
    env_define(env, "pow", value_native_fn(builtin_pow));
    env_define(env, "min", value_native_fn(builtin_min));
    env_define(env, "max", value_native_fn(builtin_max));
}
