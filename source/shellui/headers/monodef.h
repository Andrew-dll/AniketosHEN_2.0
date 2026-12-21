/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#pragma once

#include <stdint.h>

typedef int gboolean;
typedef int gint;
typedef unsigned int guint;
typedef short gshort;
typedef unsigned short gushort;
typedef long glong;
typedef unsigned long gulong;
typedef void *gpointer;
typedef const void *gconstpointer;
typedef char gchar;
typedef unsigned char guchar;

typedef int8_t gint8;
typedef uint8_t guint8;
typedef int16_t gint16;
typedef uint16_t guint16;
typedef int32_t gint32;
typedef uint32_t guint32;
typedef int64_t gint64;
typedef uint64_t guint64;
typedef float gfloat;
typedef double gdouble;
typedef uint16_t gunichar2;

typedef enum {
  MONO_IMAGE_OK,
  MONO_IMAGE_ERROR_ERRNO,
  MONO_IMAGE_MISSING_ASSEMBLYREF,
  MONO_IMAGE_IMAGE_INVALID
} MonoImageOpenStatus;

typedef guint32 mono_array_size_t;
typedef gint32 mono_array_lower_bound_t;

#define MONO_ZERO_LEN_ARRAY 1

#if defined(_MSC_VER) && defined(PLATFORM_IPHONE_XCOMP)
#define USE_UINT8_BIT_FIELD(type, field) guint8 field
#else
#define USE_UINT8_BIT_FIELD(type, field) type field
#endif

struct MonoDomain;
struct MonoAssembly;
struct MonoImage;

struct MonoMethodSignature;
struct MonoMethodDesc;
struct MonoClassField;
struct MonoProperty;
struct MonoEvent;
struct MonoThreadsSync;
struct MonoThread;
struct MonoRuntimeGenericContext;
struct MonoMarshalType;
struct MonoGenericClass;
struct MonoGenericContainer;
struct MonoClassRuntimeInfo;
struct MonoClassExt;
struct MonoArrayType;
struct MonoGenericParam;
typedef int MonoTypeEnum;

struct MonoCustomMod;
struct MonoClass;
struct MonoType;
struct MonoMethod;
struct MonoVTable;

struct MonoCustomMod {
  unsigned int required : 1;
  unsigned int token : 31;
};

struct MonoType {
  union {
    struct MonoClass *klass;
    struct MonoType *type;
    struct MonoArrayType *array;
    struct MonoMethodSignature *method;
    struct MonoGenericParam *generic_param;
    struct MonoGenericClass *generic_class;
  } data;
  unsigned int attrs : 16;
  MonoTypeEnum type : 8;
  unsigned int num_mods : 6;
  unsigned int byref : 1;
  unsigned int pinned : 1;
  struct MonoCustomMod modifiers[MONO_ZERO_LEN_ARRAY];
};

struct MonoClass {
  struct MonoClass *element_class;
  struct MonoClass *cast_class;
  struct MonoClass **supertypes;
  guint16 idepth;
  guint8 rank;
  int instance_size;

  USE_UINT8_BIT_FIELD(guint, inited : 1);
  USE_UINT8_BIT_FIELD(guint, init_pending : 1);
  USE_UINT8_BIT_FIELD(guint, size_inited : 1);
  USE_UINT8_BIT_FIELD(guint, valuetype : 1);
  USE_UINT8_BIT_FIELD(guint, enumtype : 1);
  USE_UINT8_BIT_FIELD(guint, blittable : 1);
  USE_UINT8_BIT_FIELD(guint, unicode : 1);
  USE_UINT8_BIT_FIELD(guint, wastypebuilder : 1);
  guint8 min_align;
  USE_UINT8_BIT_FIELD(guint, packing_size : 4);
  USE_UINT8_BIT_FIELD(guint, has_unity_native_intptr : 1);
  USE_UINT8_BIT_FIELD(guint, ghcimpl : 1);
  USE_UINT8_BIT_FIELD(guint, has_finalize : 1);
  USE_UINT8_BIT_FIELD(guint, marshalbyref : 1);
  USE_UINT8_BIT_FIELD(guint, contextbound : 1);
  USE_UINT8_BIT_FIELD(guint, delegate : 1);
  USE_UINT8_BIT_FIELD(guint, gc_descr_inited : 1);
  USE_UINT8_BIT_FIELD(guint, has_cctor : 1);
  USE_UINT8_BIT_FIELD(guint, has_references : 1);
  USE_UINT8_BIT_FIELD(guint, has_static_refs : 1);
  USE_UINT8_BIT_FIELD(guint, no_special_static_fields : 1);
  USE_UINT8_BIT_FIELD(guint, is_com_object : 1);
  USE_UINT8_BIT_FIELD(guint, nested_classes_inited : 1);
  USE_UINT8_BIT_FIELD(guint, interfaces_inited : 1);
  USE_UINT8_BIT_FIELD(guint, simd_type : 1);
  USE_UINT8_BIT_FIELD(guint, is_generic : 1);
  USE_UINT8_BIT_FIELD(guint, is_inflated : 1);

  guint8 exception_type;

  struct MonoClass *parent;
  struct MonoClass *nested_in;

  struct MonoImage *image;
  const char *name;
  const char *name_space;

  guint32 type_token;
  int vtable_size;

  guint16 interface_count;
  guint16 interface_id;
  guint16 max_interface_id;

  guint16 interface_offsets_count;
  struct MonoClass **interfaces_packed;
  guint16 *interface_offsets_packed;
  guint8 *interface_bitmap;

  struct MonoClass **interfaces;

  union {
    int class_size;
    int element_size;
    int generic_param_token;
  } sizes;

  guint32 flags;
  struct {
    guint32 first, count;
  } field, method;

  struct MonoMarshalType *marshal_info;

  struct MonoClassField *fields;

  struct MonoMethod **methods;

  struct MonoType this_arg;
  struct MonoType byval_arg;

  struct MonoGenericClass *generic_class;
  struct MonoGenericContainer *generic_container;

  void *reflection_info;

  void *gc_descr;

  struct MonoClassRuntimeInfo *runtime_info;

  struct MonoClass *next_class_cache;

  struct MonoMethod **vtable;

  struct MonoClassExt *ext;
};

struct MonoVTable {
  struct MonoClass *klass;
  void *gc_descr;
  struct MonoDomain *domain;
  gpointer data;
  gpointer type;
  guint8 *interface_bitmap;
  guint16 max_interface_id;
  guint8 rank;
  USE_UINT8_BIT_FIELD(guint, remote : 1);
  USE_UINT8_BIT_FIELD(guint, initialized : 1);
  USE_UINT8_BIT_FIELD(guint, init_failed : 1);
  guint32 imt_collisions_bitmap;
  struct MonoRuntimeGenericContext *runtime_generic_context;
  gpointer vtable[MONO_ZERO_LEN_ARRAY];
};

struct MonoObject {
  struct MonoVTable *vtable;
  struct MonoThreadsSync *synchronisation;
};

struct MonoString {
  struct MonoObject object;
  gint32 length;
  gunichar2 chars[MONO_ZERO_LEN_ARRAY];
};

struct MonoArrayBounds {
  mono_array_size_t length;
  mono_array_lower_bound_t lower_bound;
};

struct MonoArray {
  struct MonoObject obj;
  struct MonoArrayBounds *bounds;
  mono_array_size_t max_length;
  double vector[MONO_ZERO_LEN_ARRAY];
};

struct MonoMethod {
  guint16 flags;
  guint16 iflags;
  guint32 token;
  struct MonoClass *klass;
  struct MonoMethodSignature *signature;
  const char *name;
  unsigned int inline_info : 1;
  unsigned int inline_failure : 1;
  unsigned int wrapper_type : 5;
  unsigned int string_ctor : 1;
  unsigned int save_lmf : 1;
  unsigned int dynamic : 1;
  unsigned int is_generic : 1;
  unsigned int is_inflated : 1;
  unsigned int skip_visibility : 1;
  unsigned int verification_success : 1;
  unsigned int is_mb_open : 1;
  signed int slot : 17;
};

typedef void MonoMethodHeader;

struct MonoMethodNormal {
  struct MonoMethod method;
  MonoMethodHeader *header;
};

struct MonoMethodPInvoke {
  struct MonoMethod method;
  gpointer addr;
  guint16 piflags;
  guint16 implmap_idx;
};

struct MonoGenericInst {
  guint id;
  guint type_argc : 22;
  guint is_open : 1;
  struct MonoType *type_argv[MONO_ZERO_LEN_ARRAY];
};

struct MonoGenericContext {
  struct MonoGenericInst *class_inst;
  struct MonoGenericInst *method_inst;
};

struct MonoMethodInflated {
  union {
    struct MonoMethod method;
    struct MonoMethodNormal normal;
    struct MonoMethodPInvoke pinvoke;
  } method;
  struct MonoMethod *declaring;
  struct MonoGenericContext context;
};

#ifdef __cplusplus
extern "C" {
#endif

int replace_all(unsigned char *buffer, int *buffer_size, int buffer_capacity,
                const char *target, const char *replacement);

#ifdef __cplusplus
}
#endif
