#pragma once

#include "models.h"
#include "task.h"

#include <functional>

/// Maintains app-owned clones so the AI can read the codebase at the PR's head commit.
/// Layout under the app's data directory: `repos/<owner>/<repo>.git` (bare, blobless) and
/// `worktrees/<owner>/<repo>/pr-<n>`.
namespace RepoManager {

/// Returns the path of a checkout of the PR head, cloning or fetching as needed. Work on one repository
/// is done one request at a time. `status` is told what is happening, for showing to the user.
Task<QString> worktree(PRRef ref, QString headSHA, std::function<void(QString)> status, CancelToken cancel = {});

}
