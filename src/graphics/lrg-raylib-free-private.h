/* lrg-raylib-free-private.h - free raylib objects' CPU memory without GL
 *
 * Copyright 2026 Zach Podbielniak
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 *
 * UnloadMesh() and UnloadShader() release GPU objects and the CPU memory
 * raylib allocated for them in one call, and they need a live GL context.
 * An object finalized after the window closed (a test tearing down, an
 * editor viewport outliving its window) cannot release the GPU side,
 * which went with the context, but its CPU arrays are still ours: these
 * helpers free exactly what UnloadMesh() and UnloadShader() would.
 *
 * Use them only on the no-GL path; with a context call the raylib
 * functions.  lrg_shader_free_cpu() is for a shader that loaded: a failed
 * LoadShader() hands back raylib's default shader, whose locs belong to
 * rlgl.
 *
 * Internal header; not installed.
 */

#pragma once

#include <raylib.h>
#include <string.h>

/* lrg_mesh_free_cpu: the CPU arrays UnloadMesh() frees (raylib 6.2's
 * list), then the mesh is zeroed */
static inline void
lrg_mesh_free_cpu (Mesh *mesh)
{
	RL_FREE (mesh->vboId);
	RL_FREE (mesh->vertices);
	RL_FREE (mesh->texcoords);
	RL_FREE (mesh->normals);
	RL_FREE (mesh->colors);
	RL_FREE (mesh->tangents);
	RL_FREE (mesh->texcoords2);
	RL_FREE (mesh->indices);
	RL_FREE (mesh->boneWeights);
	RL_FREE (mesh->boneIndices);
	RL_FREE (mesh->animVertices);
	RL_FREE (mesh->animNormals);
	memset (mesh, 0, sizeof (*mesh));
}

/* lrg_shader_free_cpu: the uniform location table UnloadShader() frees,
 * for a shader that loaded */
static inline void
lrg_shader_free_cpu (Shader *shader)
{
	RL_FREE (shader->locs);
	memset (shader, 0, sizeof (*shader));
}
