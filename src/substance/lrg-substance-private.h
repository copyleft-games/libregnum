/* lrg-substance-private.h
 *
 * Copyright 2026 Ben Doty
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * What the files of src/substance/ share.
 *
 * A file becomes a SubstanceDoc: its lines as text, never changed after it is
 * read.  A material's documents (its own, what it is based on, its class) become
 * a SubstanceData: one value a property, never changed either.  Readers load the
 * pointer to it and need no lock; a reload puts a new one in its place, and the old
 * one goes when nobody can be reading it any more (_lrg_substance_enter()).  Words
 * they hand out (titles, sources, names) are interned and stay.
 */

#pragma once

#include <gio/gio.h>

#include "lrg-substance.h"
#include "lrg-substance-library.h"
#include "lrg-substance-pair.h"
#include "lrg-substance-parts.h"

G_BEGIN_DECLS

#define SUBSTANCE_AXES      (4u)
#define SUBSTANCE_MAX_BYTES (256u * 1024u)
#define SUBSTANCE_MAX_LINES (512u)        /* properties of a file */
#define SUBSTANCE_MAX_CURVE (64u)         /* points of a curve */
#define SUBSTANCE_MAX_BASES (32u)         /* a chain of based-on */
#define SUBSTANCE_MAX_NAME  (64u)
#define SUBSTANCE_MAX_FRESH (256u)        /* names of properties nobody knew before a file; each stays for ever */
/* where an exported game has the materials of the engine in its pack */
#define SUBSTANCE_PACK_PREFIX "libregnum/materials/"

/* ---- units ---- */

/* kg, m, s, K, A, angle; in halves, for Pa m^1/2 */
typedef struct
{
	gdouble factor;
	gint    dims[6];
	gdouble offset;      /* of a temperature scale alone */
} SubstanceUnit;

G_GNUC_INTERNAL
gboolean _lrg_substance_unit_parse (const gchar    *text,
                                    SubstanceUnit  *out,
                                    GError        **error);

/* ---- rules ---- */

typedef struct _SubstanceRule SubstanceRule;

/* the value of @property; NaN stops the rule */
typedef gdouble (*SubstanceRuleAsk) (guint    property,
                                     gpointer data);

G_GNUC_INTERNAL
SubstanceRule * _lrg_substance_rule_new (const gchar  *text,
                                         GError      **error);
G_GNUC_INTERNAL
SubstanceRule * _lrg_substance_rule_ref (SubstanceRule *self);
G_GNUC_INTERNAL
void _lrg_substance_rule_unref (SubstanceRule *self);
G_GNUC_INTERNAL
gdouble _lrg_substance_rule_run (const SubstanceRule *self,
                                 SubstanceRuleAsk     ask,
                                 gpointer             data);
/* the properties it asks for, as often as it does */
G_GNUC_INTERNAL
const guint * _lrg_substance_rule_get_inputs (const SubstanceRule *self,
                                              guint               *out_n);
G_GNUC_INTERNAL
const gchar * _lrg_substance_rule_get_text (const SubstanceRule *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (SubstanceRule, _lrg_substance_rule_unref)

/* ---- the registry ---- */

/* the handle of @name; made, undeclared, when it is new.  0 when it is no name
 * or there are too many */
G_GNUC_INTERNAL
guint _lrg_substance_property_intern (const gchar *name);
G_GNUC_INTERNAL
SubstanceRule * _lrg_substance_property_get_rule (guint property);
/* As lrg_substance_property_register(), for one that a file tells of: what a file said
 * before gives way, what code or the engine said does not. */
G_GNUC_INTERNAL
guint _lrg_substance_property_declare_of_file (const LrgSubstanceProperty  *wanted,
                                               GError                     **error);
/* grows with each declaration */
G_GNUC_INTERNAL
guint _lrg_substance_property_get_generation (void);
G_GNUC_INTERNAL
gboolean _lrg_substance_name_is_good (const gchar *name);
/* how many letters differ */
G_GNUC_INTERNAL
guint _lrg_substance_distance (const gchar *a,
                               const gchar *b);

/* ---- files ---- */

/* The whole of a file that is one, and no larger than a material may be; with a '\0'
 * after it. */
G_GNUC_INTERNAL
gchar * _lrg_substance_read_file (const gchar  *path,
                                  gsize        *out_length,
                                  GError      **error);

typedef struct
{
	gchar   *name;
	guint    line;                       /* 0: not known */
	gchar   *value;                      /* nullable */
	gchar   *rule;                       /* nullable */
	gchar   *source;                     /* nullable */
	gboolean guess;
	gchar  **points[SUBSTANCE_AXES];     /* x, y, x, y, ... ; nullable */
} SubstanceEntry;

typedef struct
{
	gint       ref_count;
	gchar     *path;                     /* nullable */
	gchar     *name;
	gchar     *type;
	gchar     *title;                    /* nullable */
	gchar     *based_on;                 /* nullable */
	gchar     *class_name;               /* nullable */
	gchar     *about;                    /* nullable */
	gchar     *parts;                    /* its lines "layers:", "bars:" and "fibres:", nullable */
	GPtrArray *entries;                  /* SubstanceEntry */
	GPtrArray *pairs;                    /* SubstancePairDoc, of a file of pairs */
	GPtrArray *properties;               /* SubstancePropertyDoc, of a file of those */
} SubstanceDoc;

typedef struct
{
	LrgSubstanceProperty *property;
	guint                 line;
} SubstancePropertyDoc;

typedef struct
{
	gchar     *first;
	gchar     *second;
	guint      line;
	GPtrArray *entries;
	gchar     *path;
} SubstancePairDoc;

G_GNUC_INTERNAL
SubstanceDoc * _lrg_substance_doc_new_from_data (const gchar  *name,
                                                 const gchar  *path,
                                                 const gchar  *data,
                                                 gsize         length,
                                                 GError      **error);
G_GNUC_INTERNAL
SubstanceDoc * _lrg_substance_doc_new_from_file (const gchar  *name,
                                                 const gchar  *path,
                                                 GError      **error);
G_GNUC_INTERNAL
SubstanceDoc * _lrg_substance_doc_ref (SubstanceDoc *self);
G_GNUC_INTERNAL
void _lrg_substance_doc_unref (SubstanceDoc *self);
G_GNUC_INTERNAL
SubstanceDoc * _lrg_substance_doc_copy (const SubstanceDoc *self);
G_GNUC_INTERNAL
gchar * _lrg_substance_doc_to_data (const SubstanceDoc *self);
/* a text as a file has it, in quotes when it needs them; @inside: of { } */
G_GNUC_INTERNAL
void _lrg_substance_append_text (GString     *out,
                                 const gchar *text,
                                 gboolean     inside);
/* its lines, without its source */
G_GNUC_INTERNAL
void _lrg_substance_append_entry (GString              *out,
                                  const SubstanceEntry *entry);
G_GNUC_INTERNAL
SubstanceEntry * _lrg_substance_entry_new (const gchar *name);
G_GNUC_INTERNAL
void _lrg_substance_entry_free (SubstanceEntry *self);

G_DEFINE_AUTOPTR_CLEANUP_FUNC (SubstanceDoc, _lrg_substance_doc_unref)

/* ---- values ---- */

typedef struct
{
	gboolean logarithmic;
	guint    n;
	gdouble *x;
	gdouble *y;                          /* shares of the value's base */
} SubstanceCurve;

typedef struct
{
	guint              property;
	LrgSubstanceKind   kind;
	LrgSubstanceOrigin origin;
	gboolean           guess;
	gdouble            base;
	gdouble            plain;            /* in the usual surroundings */
	SubstanceCurve    *curves[SUBSTANCE_AXES];
	SubstanceRule     *rule;
	gfloat             color[4];
	const gchar       *text;             /* interned, as the next two; nullable */
	const gchar       *source;
	const gchar       *from;             /* the material or class it stands in */
} SubstanceValue;

typedef struct
{
	guint           n_slots;
	guint16        *slots;               /* property -> 1 + index of values */
	guint           n_values;
	SubstanceValue *values;
	const gchar    *class_name;          /* interned */
	const gchar   **lineage;             /* itself, what it is based on, ..., class; interned */
	guint64         stamp;               /* of its contents */
	gchar          *parts;               /* what it is put together from, for LrgLaminate; nullable */
} SubstanceData;

/* what @entry says of a property; @old, its value further down the chain, gives
 * the shape of its curves when only a number is written */
G_GNUC_INTERNAL
gboolean _lrg_substance_value_init (SubstanceValue        *self,
                                    const SubstanceEntry  *entry,
                                    const SubstanceValue  *old,
                                    const gchar           *where,
                                    GError               **error);
G_GNUC_INTERNAL
void _lrg_substance_value_clear (SubstanceValue *self);
G_GNUC_INTERNAL
gdouble _lrg_substance_value_curves (const SubstanceValue *self,
                                     const gdouble        *at);

/* @docs: the material first, what it is based on after it; @classes likewise */
G_GNUC_INTERNAL
SubstanceData * _lrg_substance_data_new (GPtrArray  *docs,
                                         GPtrArray  *classes,
                                         GError    **error);
G_GNUC_INTERNAL
void _lrg_substance_data_free (SubstanceData *self);
/* @words: interned */
G_GNUC_INTERNAL
const gchar ** _lrg_substance_intern_list (GPtrArray *words);

/* ---- changing files ---- */

/* Whether the file is one of the engine or of a pack, which are not written to. */
/* @value as the reader of files takes it, also "{ value: 30 GPa, temperature: { ... } }" */
G_GNUC_INTERNAL
SubstanceEntry * _lrg_substance_read_value (const gchar  *property,
                                            const gchar  *value,
                                            const gchar  *source,
                                            GError      **error);
/* For a worker, about the thread that calls: problems that libraries find from now on are
 * emitted by the main context, where those who listen are. */
G_GNUC_INTERNAL
void _lrg_substance_library_tell_later (gboolean later);
G_GNUC_INTERNAL
gboolean _lrg_substance_library_is_foreign (LrgSubstanceLibrary *self,
                                            const gchar         *path);
/* What lrg_substance_library_change() would write, and what is there now. */
G_GNUC_INTERNAL
gboolean _lrg_substance_library_plan (LrgSubstanceLibrary  *self,
                                      LrgSubstance         *substance,
                                      const gchar          *property,
                                      const gchar          *value,
                                      const gchar          *source,
                                      gchar               **out_path,
                                      gchar               **out_before,
                                      gchar               **out_after,
                                      GError              **error);
/* "Sea glass" -> "sea-glass"; NULL when nothing is left */
G_GNUC_INTERNAL
gchar * _lrg_substance_name_of_title (const gchar *title);

/* ---- materials ---- */

G_GNUC_INTERNAL
LrgSubstance * _lrg_substance_new (LrgSubstanceLibrary *library,
                                   SubstanceDoc        *doc,
                                   SubstanceData       *data);
/* A material of its own that is @substance but for one value, of which nobody is told;
 * NULL when it cannot be. */
G_GNUC_INTERNAL
LrgSubstance * _lrg_substance_new_with (LrgSubstance *substance,
                                        const gchar  *property,
                                        const gchar  *value);
/* takes @data; FALSE when it says the same as before.  @quiet: nobody has seen @self yet,
 * so no answer that is kept anywhere hangs on it. */
G_GNUC_INTERNAL
gboolean _lrg_substance_replace (LrgSubstance  *self,
                                 SubstanceDoc  *doc,
                                 SubstanceData *data,
                                 gboolean       quiet);
G_GNUC_INTERNAL
SubstanceDoc * _lrg_substance_ref_doc (LrgSubstance *self);
G_GNUC_INTERNAL
LrgSubstanceLibrary * _lrg_substance_ref_library (LrgSubstance *self);
/* Between the two nothing that is read goes away; nests.  Not to be held while waiting
 * for anything. */
G_GNUC_INTERNAL
gpointer _lrg_substance_enter (void);
G_GNUC_INTERNAL
void _lrg_substance_leave (gpointer reader);
/* tables that were replaced and are not freed yet */
G_GNUC_INTERNAL
guint _lrg_substance_get_n_waiting (void);
/* after _lrg_substance_enter(), and only until _lrg_substance_leave() */
G_GNUC_INTERNAL
const SubstanceData * _lrg_substance_get_data (LrgSubstance *self);
G_GNUC_INTERNAL
void _lrg_substance_emit_changed (LrgSubstance *self);
/* Another number whenever a material, a pair or a folder of some library is another one:
 * whoever keeps what follows from them compares it and works it out again. */
G_GNUC_INTERNAL
void _lrg_substance_note_change (void);
G_GNUC_INTERNAL
guint _lrg_substance_get_changes (void);

/* ---- pairs ---- */

/* What all files of pairs say, never changed after it is made. */
typedef struct _SubstanceExceptions SubstanceExceptions;

/* @docs: the first in the search goes first; a line that makes no sense is left
 * out and told in @problems */
G_GNUC_INTERNAL
SubstanceExceptions * _lrg_substance_exceptions_new (GPtrArray *docs,
                                                     GPtrArray *problems);
G_GNUC_INTERNAL
SubstanceExceptions * _lrg_substance_exceptions_ref (SubstanceExceptions *self);
G_GNUC_INTERNAL
void _lrg_substance_exceptions_unref (SubstanceExceptions *self);
/* of all that fit the two families the nearest */
G_GNUC_INTERNAL
const SubstanceValue * _lrg_substance_exceptions_find (const SubstanceExceptions *self,
                                                       const gchar * const       *first,
                                                       const gchar * const       *second,
                                                       guint                      property);
/* takes @exceptions */
G_GNUC_INTERNAL
LrgSubstancePair * _lrg_substance_pair_new (LrgSubstance        *first,
                                            LrgSubstance        *second,
                                            SubstanceExceptions *exceptions);

/* ---- the library ---- */

/* everything @doc stands on; the library's lock is taken */
G_GNUC_INTERNAL
SubstanceData * _lrg_substance_library_build (LrgSubstanceLibrary  *self,
                                              SubstanceDoc         *doc,
                                              GError              **error);
/* a property was declared after @substance was read */
G_GNUC_INTERNAL
void _lrg_substance_library_renew (LrgSubstanceLibrary *self,
                                   LrgSubstance        *substance);
/* What the default library shall know; a word is kept, and nothing read, while
 * nobody has asked for a material yet.  A level says which project it is in. */
G_GNUC_INTERNAL
void _lrg_substance_library_note_level (const gchar *folder);
/* The project that is open in an editor.  It counts in place of the one around the level
 * until the next level begins; the level's own folder stays.  NULL: it was closed, and
 * neither it nor the level that was played last has materials any more. */
G_GNUC_INTERNAL
void _lrg_substance_library_note_project (const gchar *root);
/* For who makes a level only to look at it: the level and the project noted before it, to
 * be given back afterwards. */
typedef struct
{
	gchar    *level;
	gchar    *project;
	gboolean  project_noted;
} SubstanceNotes;
G_GNUC_INTERNAL
void _lrg_substance_library_keep_notes (SubstanceNotes *out);
/* takes what is in @notes */
G_GNUC_INTERNAL
void _lrg_substance_library_return_notes (SubstanceNotes *notes);
/* takes what is in @notes: the project that was open then counts again, if one was, and
 * the level noted since stays when it is of that project */
G_GNUC_INTERNAL
void _lrg_substance_library_return_project (SubstanceNotes *notes);
/* The folders on disk in which files are looked for, those inside others too, as deep as
 * the library goes: a level's folder without what is in it. */
G_GNUC_INTERNAL
gchar ** _lrg_substance_library_list_searched (LrgSubstanceLibrary *self);
/* a pack that was opened: a name kept, nothing read */
G_GNUC_INTERNAL
void _lrg_substance_library_note_pack (const gchar *filename,
                                       const gchar *password);
/* the text @name of the last pack that has it, NULL */
G_GNUC_INTERNAL
gchar * _lrg_substance_library_read_packed (const gchar *name);
/* data/materials of the engine, NULL when it was left behind */
G_GNUC_INTERNAL
gchar * _lrg_substance_library_find_engine_folder (void);
/* whether @name ends as files of materials do */
G_GNUC_INTERNAL
gboolean _lrg_substance_is_file_name (const gchar *name);
G_GNUC_INTERNAL
void _lrg_substance_library_note_mod (const gchar *folder,
                                      gboolean     there);

/* ---- the parts ---- */

/* what a file says of @thing: the level of a world, a component of an entity, %NULL for
 * the project; code comes before it */
G_GNUC_INTERNAL
void _lrg_substance_parts_set_of_file (GObject           *thing,
                                       LrgSubstanceParts *parts);
G_GNUC_INTERNAL
LrgSubstanceParts * _lrg_substance_parts_get_of_file (GObject *thing);
/* "materials:" of the project whose whole file is @text, nullable; @called is for messages */
G_GNUC_INTERNAL
void _lrg_substance_parts_enter_project (const gchar *text,
                                         const gchar *called);
/* the same from a file, nullable; for editors */
G_GNUC_INTERNAL
void _lrg_substance_parts_read_project (const gchar *manifest);

/* ---- levels ---- */

/* What a project and a level say of all parts and their constants, before any entity
 * asks.  @manifest: the project.ryaml, NULL for that of the pack a game was handed out in,
 * should there be one; @parts: what the file of the level says.  @aside: the level is only
 * looked at, on a thread of its own: what counts for the whole program stays as it is. */
G_GNUC_INTERNAL
void _lrg_substance_level_enter (LrgWorld3D        *world,
                                 const gchar       *manifest,
                                 LrgSubstanceParts *parts,
                                 gboolean           aside);
/* @world was emptied: what files said of it and what its things have been through goes,
 * what code said of it stays */
G_GNUC_INTERNAL
void _lrg_substance_level_clear (LrgWorld3D *world);

G_END_DECLS
