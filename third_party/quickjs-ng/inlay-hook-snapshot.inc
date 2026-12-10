/* Inlay extension for QuickJS-NG v0.18: the only code relying on private writer
 * state. Decode uses the stock reader, bytecode/SAB disabled, references enabled.
 * The two wrapper levels contain only hook component/slot records, NOT user objects.
 * Ordinary user data is serialized by the unmodified-format JS_WriteObjectRec. */
#include "inlay-hook-snapshot.h"

/* This adapter depends on private writer invariants. A version bump must review
 * the exact rebase checklist and run the two acceptance gates in UPSTREAM.md. */
#if QJS_VERSION_MAJOR != 0 || QJS_VERSION_MINOR != 18 || QJS_VERSION_PATCH != 0 || BC_VERSION != 29
#error "Review Inlay hook snapshot integration before upgrading QuickJS-NG"
#endif

static int snapshot_expired(BCWriterState* s) {
    JSRuntime* rt = s->ctx->rt;
    return dbuf_error(&s->dbuf) || s->dbuf.size > s->snapshot_limit ||
           (rt->interrupt_handler && rt->interrupt_handler(s->ctx, rt->interrupt_opaque));
}

/* Arrays are special: the stock writer uses property lookup, which might call a
 * user's getter (including one inherited through a hole) on the *live* VM. Migrating
 * data must not execute app code. A value descriptor is safe; an accessor/proxy
 * belongs to its VM and resets its whole slot exactly like an object accessor. */
static JSValue snapshot_array_item(BCWriterState* s, JSValueConst obj, uint32_t index) {
    JSContext* c = s->ctx;
    JSAtom key = JS_NewAtomUInt32(c, index);
    if (key == JS_ATOM_NULL)
        return JS_EXCEPTION;
    JSValueConst current = obj;
    JSValue result = JS_UNDEFINED;
    while (JS_IsObject(current)) {
        if (c->rt->interrupt_handler && c->rt->interrupt_handler(c, c->rt->interrupt_opaque)) {
            result = JS_EXCEPTION;
            break;
        }
        JSObject* p = JS_VALUE_GET_OBJ(current);
        if (p->is_exotic && p->class_id != JS_CLASS_ARRAY) {
            BC_UNTRANSFERABLE(s);
            result = JS_EXCEPTION;
            break;
        }
        JSPropertyDescriptor desc;
        int found = JS_GetOwnProperty(c, &desc, current, key);
        if (found < 0) {
            result = JS_EXCEPTION;
            break;
        }
        if (found) {
            if (desc.flags & JS_PROP_GETSET) {
                JS_FreeValue(c, desc.value);
                BC_UNTRANSFERABLE(s);
                result = JS_EXCEPTION;
            } else
                result = desc.value;
            JS_FreeValue(c, desc.getter);
            JS_FreeValue(c, desc.setter);
            break;
        }
        if (!p->shape->proto)
            break;
        current = JS_MKPTR(JS_TAG_OBJECT, p->shape->proto);
    }
    JS_FreeAtom(c, key);
    return result;
}

static void snapshot_rewind(BCWriterState* s, size_t bytes, int refs, int atoms) {
    JSObjectList* list = &s->object_list;
    while (list->object_count > refs) {
        JSObjectListEntry* e = &list->object_tab[--list->object_count];
        uint32_t h = js_object_list_get_hash(e->obj, list->hash_size);
        /* Inserts prepend; hash resizes replay in insertion order. The reverse
         * suffix is always at the head of its bucket, even after a resize. */
        assert(list->hash_table[h] == (uint32_t)list->object_count);
        list->hash_table[h] = e->hash_next;
    }
    while (s->idx_to_atom_count > atoms) {
        JSAtom atom = s->idx_to_atom[--s->idx_to_atom_count];
        s->atom_to_idx[atom - s->first_atom] = 0;
    }
    s->dbuf.size = bytes;
}

static int snapshot_record(BCWriterState* s, JSValueConst obj, bool components) {
    JSContext* c = s->ctx;
    if (!JS_IsObject(obj) || JS_VALUE_GET_OBJ(obj)->class_id != JS_CLASS_OBJECT)
        return -1;
    const int existing = js_object_list_find(c, &s->object_list, JS_VALUE_GET_OBJ(obj));
    if (existing >= 0) {
        bc_put_u8(s, BC_TAG_OBJECT_REFERENCE);
        bc_put_leb128(s, (uint32_t)existing);
        return 0;
    }
    if (js_object_list_add(c, &s->object_list, JS_VALUE_GET_OBJ(obj)))
        return -1;
    JSPropertyEnum* names = NULL;
    uint32_t n = 0, kept = 0;
    if (JS_GetOwnPropertyNames(c, &names, &n, obj, JS_GPN_STRING_MASK | JS_GPN_ENUM_ONLY) < 0)
        return -1;
    if (components && n == 0) {
        JS_FreePropertyEnum(c, names, n);
        return 1;
    } // no state to charge
    bc_put_u8(s, BC_TAG_OBJECT);
    size_t count_at = s->dbuf.size;
    bc_put_leb128(s, n);
    const size_t data_at = s->dbuf.size;
    int failed = 0;
    for (uint32_t i = 0; i < n && !failed; i++) {
        if (snapshot_expired(s)) {
            failed = 1;
            break;
        }
        size_t bytes = s->dbuf.size;
        int refs = s->object_list.object_count, atoms = s->idx_to_atom_count;
        JSPropertyDescriptor d;
        int found = JS_GetOwnProperty(c, &d, obj, names[i].atom);
        if (found != 1) {
            failed = 1;
            break;
        }
        s->optional_root_unsupported = false;
        int ret = (d.flags & JS_PROP_GETSET) || bc_put_atom(s, names[i].atom) ||
                  (components ? snapshot_record(s, d.value, false) : JS_WriteObjectRec(s, d.value));
        JS_FreeValue(c, d.value);
        JS_FreeValue(c, d.getter);
        JS_FreeValue(c, d.setter);
        if (ret && !components && s->optional_root_unsupported && !dbuf_error(&s->dbuf)) {
            if (JS_HasException(c))
                JS_FreeValue(c, JS_GetException(c));
            snapshot_rewind(s, bytes, refs, atoms);
        } else if (ret)
            failed = 1;
        else
            ++kept;
    }
    JS_FreePropertyEnum(c, names, n);
    if (failed || dbuf_error(&s->dbuf))
        return -1;
    if (kept != n) {
        uint8_t count[5];
        int k = 0;
        uint32_t value = kept;
        do {
            count[k++] = (uint8_t)((value & 127u) | (value >= 128u ? 128u : 0u));
            value >>= 7;
        } while (value);
        memcpy(s->dbuf.buf + count_at, count, k);
        if (count_at + k < data_at) {
            memmove(s->dbuf.buf + count_at + k, s->dbuf.buf + data_at, s->dbuf.size - data_at);
            s->dbuf.size -= data_at - count_at - k;
        }
    }
    return 0;
}

JSValue inlay_qjs_snapshot_hooks(JSContext* from, JSContext* to, JSValueConst hooks, size_t byte_limit) {
    BCWriterState w;
    bc_writer_init(&w, from, JS_WRITE_OBJ_REFERENCE);
    w.snapshot_limit = byte_limit;
    JSValue result = JS_EXCEPTION;
    const int record = byte_limit ? snapshot_record(&w, hooks, true) : -1;
    if (record == 1)
        result = JS_NewObjectProto(to, JS_NULL);
    else if (record == 0 && !snapshot_expired(&w) && !bc_writer_finish(&w) && !snapshot_expired(&w)) {
        result = JS_ReadObject(to, w.dbuf.buf, w.dbuf.size, JS_READ_OBJ_REFERENCE);
    }
    if (JS_IsException(result) && w.dbuf.size > byte_limit && !JS_HasException(to))
        JS_ThrowRangeError(to, "Hook snapshot exceeds max_state_bytes (%zu)", byte_limit);
    bc_writer_free_tables(&w);
    dbuf_free(&w.dbuf);
    return result;
}
