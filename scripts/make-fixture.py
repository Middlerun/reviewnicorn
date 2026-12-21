#!/usr/bin/env python3
"""Writes a made-up pull request for running Reviewnicorn without GitHub or Claude.

    scripts/make-fixture.py <directory>

creates <directory>/fixture.json, which REVIEWNICORN_MOCK reads in place of GitHub's API, and
<directory>/data, a data folder (REVIEWNICORN_DATA_DIR) already holding the AI's summaries and groups for
that pull request, so nothing is sent to Claude. Then:

    REVIEWNICORN_MOCK=<directory>/fixture.json REVIEWNICORN_DATA_DIR=<directory>/data Reviewnicorn -pr acme/rocket#42
"""
import hashlib
import json
import os
import sys

ANALYSIS_PROMPT_VERSION = 4  # Analysis::promptVersion in src/core/analysis.h
GROUPING_PROMPT_VERSION = 1  # Grouping::promptVersion

def user(login):
    return {"login": login, "avatarUrl": ""}

def meta(node_id, body, mine=False, reactions=()):
    return {
        "id": node_id, "body": body, "viewerCanUpdate": mine, "viewerCanDelete": mine,
        "reactionGroups": [{"content": content, "viewerHasReacted": reacted, "reactors": {"totalCount": count}}
                           for content, count, reacted in reactions],
    }

THROTTLE_OLD = """package launch

import (
	"errors"
	"time"
)

// Throttle limits how often the engines may be relit.
type Throttle struct {
	interval time.Duration
	last     time.Time
}

func NewThrottle(interval time.Duration) *Throttle {
	return &Throttle{interval: interval}
}

// Allow reports whether enough time has passed since the last ignition.
func (t *Throttle) Allow(now time.Time) bool {
	if now.Sub(t.last) < t.interval {
		return false
	}
	t.last = now
	return true
}

var ErrTooSoon = errors.New("launch: too soon to relight")

func (t *Throttle) Check(now time.Time) error {
	if !t.Allow(now) {
		return ErrTooSoon
	}
	return nil
}
""" + "".join(f"\n// padding line {n}, so there is something to reveal below the change\n" for n in range(1, 31))

THROTTLE_PATCH = """@@ -3,6 +3,7 @@ package launch
 import (
 	"errors"
+	"sync"
 	"time"
 )
 
 // Throttle limits how often the engines may be relit.
@@ -9,6 +10,7 @@ type Throttle struct {
 type Throttle struct {
+	mu       sync.Mutex
 	interval time.Duration
 	last     time.Time
 }
 
 func NewThrottle(interval time.Duration) *Throttle {
@@ -18,7 +20,9 @@ func NewThrottle(interval time.Duration) *Throttle {
 
 // Allow reports whether enough time has passed since the last ignition.
 func (t *Throttle) Allow(now time.Time) bool {
-	if now.Sub(t.last) < t.interval {
+	t.mu.Lock()
+	defer t.mu.Unlock()
+	if !t.last.IsZero() && now.Sub(t.last) < t.interval {
 		return false
 	}
 	t.last = now"""

def apply(old, patch):
    """The new file text, from the old text and a patch."""
    lines, out, at = old.split("\n"), [], 0
    for line in patch.split("\n"):
        if line.startswith("@@"):
            start = int(line.split(" ")[1].split(",")[0][1:]) - 1
            out += lines[at:start]
            at = start
        elif line.startswith("+"):
            out.append(line[1:])
        elif line.startswith("-"):
            at += 1
        else:
            out.append(lines[at])
            at += 1
    return "\n".join(out + lines[at:])

def added(text):
    lines = text.rstrip("\n").split("\n")
    return f"@@ -0,0 +1,{len(lines)} @@\n" + "\n".join("+" + line for line in lines)

THROTTLE_TEST = """package launch

import (
	"sync"
	"testing"
	"time"
)

func TestThrottleIsSafeForConcurrentUse(t *testing.T) {
	throttle := NewThrottle(time.Minute)
	now := time.Now()
	var wg sync.WaitGroup
	allowed := make(chan bool, 64)
	for i := 0; i < 64; i++ {
		wg.Add(1)
		go func() {
			defer wg.Done()
			allowed <- throttle.Allow(now)
		}()
	}
	wg.Wait()
	close(allowed)
	count := 0
	for ok := range allowed {
		if ok {
			count++
		}
	}
	if count != 1 {
		t.Fatalf("expected exactly one ignition, got %d", count)
	}
}
"""

LONG_LINE = "const telemetryFields = [" + ", ".join(f'"field_{n}"' for n in range(40)) + "];"
DASHBOARD_PATCH = f"""@@ -1,8 +1,10 @@
 import {{ render }} from "./render";
+import {{ formatCountdown }} from "./countdown";
 
 {LONG_LINE}
 
 export function dashboard(state) {{
-  return render(state.engines, telemetryFields);
+  const countdown = formatCountdown(state.secondsToLaunch);
+  return render(state.engines, telemetryFields, {{ countdown }});
 }}
 
 export default dashboard;"""

COUNTDOWN = """// Formats seconds as T-minus text.
export function formatCountdown(seconds) {
  if (seconds == null) return "HOLD";
  const sign = seconds < 0 ? "+" : "-";
  const total = Math.abs(Math.round(seconds));
  const minutes = String(Math.floor(total / 60)).padStart(2, "0");
  const rest = String(total % 60).padStart(2, "0");
  return `T${sign}${minutes}:${rest}`;
}
"""

FILES = [
    ("internal/launch/throttle.go", "modified", THROTTLE_PATCH, None),
    ("internal/launch/throttle_test.go", "added", added(THROTTLE_TEST), None),
    ("web/dashboard.js", "modified", DASHBOARD_PATCH, None),
    ("web/countdown.js", "added", added(COUNTDOWN), None),
    ("docs/operations.md", "renamed", None, "docs/ops.md"),
    ("web/assets/logo.png", "modified", None, None),
    ("go.sum", "modified", "@@ -1,2 +1,2 @@\n-example.com/telemetry v1.4.0 h1:aaaa\n+example.com/telemetry v1.4.1 h1:bbbb\n example.com/thrust v0.9.2 h1:cccc", None),
]

def rest_file(path, status, patch, previous):
    lines = patch.split("\n") if patch else []
    entry = {
        "filename": path, "status": status, "sha": hashlib.sha1(((patch or "") + path).encode()).hexdigest(),
        "additions": sum(1 for line in lines if line.startswith("+")),
        "deletions": sum(1 for line in lines if line.startswith("-")),
    }
    if patch:
        entry["patch"] = patch
    if previous:
        entry["previous_filename"] = previous
    return entry

def main(directory):
    files = [rest_file(*file) for file in FILES]
    head = "4f2a9c1d7e8b6a5c3d2e1f0a9b8c7d6e5f4a3b2c"
    thread_comment = {
        "databaseId": 9001, "createdAt": "2026-12-18T10:12:00Z", "author": user("mireille"),
        "bodyHTML": "<p>Does a zero <code>last</code> really mean “never lit”? A clock reset could give us one too.</p>",
        "diffHunk": "@@ -18,7 +20,9 @@ func NewThrottle\n func (t *Throttle) Allow(now time.Time) bool {\n-\tif now.Sub(t.last) < t.interval {\n+\tt.mu.Lock()\n+\tdefer t.mu.Unlock()\n+\tif !t.last.IsZero() && now.Sub(t.last) < t.interval {",
        **meta("C_9001", "Does a zero `last` really mean “never lit”? A clock reset could give us one too.", reactions=[("THUMBS_UP", 2, False)]),
    }
    reply = {
        "databaseId": 9002, "createdAt": "2026-12-18T11:40:00Z", "author": user("octocat"),
        "bodyHTML": "<p>Good point. The flight clock is monotonic, but I'll add a comment saying we rely on that.</p>", "diffHunk": "",
        **meta("C_9002", "Good point. The flight clock is monotonic, but I'll add a comment saying we rely on that.", mine=True),
    }
    pr = {
        "id": "PR_42", "title": "Make the relight throttle safe for concurrent use", "state": "OPEN", "isDraft": False,
        "isInMergeQueue": False, "url": "https://github.com/acme/rocket/pull/42", "createdAt": "2026-12-17T09:00:00Z",
        "body": "The throttle was read and written from two goroutines.\n\n- guard it with a mutex\n- show the countdown on the dashboard",
        "bodyHTML": "<p>The throttle was read and written from two goroutines. Follows <a href=\"https://github.com/acme/rocket/pull/57\">#57</a>.</p><ul><li>guard it with a <code>sync.Mutex</code></li><li>show the countdown on the dashboard</li></ul><table><tr><th>Engine</th><th>Before</th><th>After</th></tr><tr><td>Main</td><td>racy</td><td>safe</td></tr></table><pre><code>go test -race ./internal/launch</code></pre><details><summary>How it was tested</summary><p>Ran <code>go test -race</code> 200 times; see <code>throttle_test.go</code>.</p><details><summary>Full output</summary><pre><code>ok  \trocket/internal/launch\t1.204s</code></pre></details></details><details><summary>Follow-ups</summary><p>Retire the old uplink.</p></details>",
        "viewerCanUpdate": False, "reactionGroups": [{"content": "ROCKET", "viewerHasReacted": True, "reactors": {"totalCount": 3}}],
        "author": user("ada"), "baseRefName": "main", "headRefName": "ada/throttle-mutex", "headRefOid": head,
        "additions": sum(f["additions"] for f in files), "deletions": sum(f["deletions"] for f in files), "reviewDecision": "REVIEW_REQUIRED",
        "reviewThreads": {"nodes": [{
            "id": "T_1", "isResolved": False, "isOutdated": False, "path": "internal/launch/throttle.go", "line": 25,
            "originalLine": 25, "diffSide": "RIGHT", "startLine": None, "comments": {"nodes": [thread_comment, reply]},
        }]},
        # With --stack, this pull request sits on top of #51 in a stack, to show the stack's merge options.
        "stackEntry": {"position": 2} if "--stack" in sys.argv else None,
        "stack": {"number": 1, "baseRefName": "main", "size": 2, "entries": {"nodes": [
            {"position": 1, "pullRequest": {"number": 51, "title": "Document the abort sequence", "state": "OPEN", "isDraft": False}},
            {"position": 2, "pullRequest": {"number": 42, "title": "Make the relight throttle safe for concurrent use", "state": "OPEN", "isDraft": False}},
        ]}} if "--stack" in sys.argv else None,
        "reviewRequests": {"nodes": [{"asCodeOwner": True, "requestedReviewer": user("octocat")},
                                     {"asCodeOwner": False, "requestedReviewer": {"name": "Propulsion", "slug": "propulsion"}}]},
        "latestReviews": {"nodes": [{"state": "COMMENTED", "author": user("mireille")}, {"state": "APPROVED", "author": user("grace")}]},
        "commits": {"nodes": [{"commit": {"statusCheckRollup": {"contexts": {"nodes": [
            {"__typename": "CheckRun", "id": "CR_1", "name": "build", "status": "COMPLETED", "conclusion": "SUCCESS", "detailsUrl": "https://example.com/1", "isRequired": True},
            {"__typename": "CheckRun", "id": "CR_2", "name": "test (race detector)", "status": "COMPLETED", "conclusion": "FAILURE", "detailsUrl": "https://example.com/2", "isRequired": True},
            {"__typename": "CheckRun", "id": "CR_3", "name": "lint", "status": "IN_PROGRESS", "conclusion": None, "detailsUrl": "https://example.com/3", "isRequired": False},
            {"__typename": "StatusContext", "id": "SC_1", "context": "deploy/preview", "state": "SUCCESS", "targetUrl": "https://example.com/4", "isRequired": False},
        ]}}}}]},
    }
    timeline = [
        {"__typename": "PullRequestCommit", "commit": {
            "oid": head, "abbreviatedOid": head[:7], "messageHeadline": "Guard the throttle with a mutex", "committedDate": "2026-12-17T08:50:00Z",
            "url": "https://github.com/acme/rocket/commit/" + head, "author": {"name": "Ada", "user": user("ada")}, "statusCheckRollup": {"state": "FAILURE"}}},
        {"__typename": "ReviewRequestedEvent", "id": "E_1", "createdAt": "2026-12-17T09:01:00Z", "actor": user("ada"), "requestedReviewer": {"login": "octocat"}},
        {"__typename": "PullRequestReview", "bodyHTML": "<p>One question inline, otherwise this looks right.</p>", "state": "COMMENTED",
         "submittedAt": "2026-12-18T10:12:30Z", "author": user("mireille"), "comments": {"nodes": [{"id": "C_9001"}]},
         **meta("R_1", "One question inline, otherwise this looks right.")},
        {"__typename": "IssueComment", "createdAt": "2026-12-18T12:00:00Z", "author": user("octocat"),
         "bodyHTML": "<p>I'll take the Go side; could someone from <strong>web</strong> look at the dashboard?</p>",
         **meta("IC_1", "I'll take the Go side; could someone from **web** look at the dashboard?", mine=True, reactions=[("EYES", 1, False)])},
        {"__typename": "PullRequestReview", "bodyHTML": "", "state": "APPROVED", "submittedAt": "2026-12-19T08:00:00Z",
         "author": user("grace"), "comments": {"nodes": []}, **meta("R_2", "")},
    ]
    inbox_fields = {
        "state": "OPEN", "isInMergeQueue": False, "baseRefName": "main", "repository": {"name": "rocket", "owner": {"login": "acme"}},
        "latestOpinionatedReviews": {"nodes": []}, "stackEntry": None,
    }
    inbox = [
        {**inbox_fields, "section": "requested", "number": 42, "title": pr["title"], "isDraft": False, "updatedAt": "2026-12-19T08:00:00Z",
         "additions": pr["additions"], "deletions": pr["deletions"], "changedFiles": len(files), "reviewDecision": "REVIEW_REQUIRED",
         "files": {"nodes": [{"path": f["filename"]} for f in files]}, "author": user("ada")},
        {**inbox_fields, "section": "requested", "number": 57, "title": "Retire the old telemetry uplink", "isDraft": True, "updatedAt": "2026-12-15T16:30:00Z",
         "additions": 12, "deletions": 840, "changedFiles": 9, "reviewDecision": None, "files": {"nodes": []}, "author": user("grace")},
        {**inbox_fields, "section": "authored", "number": 51, "title": "Document the abort sequence", "isDraft": False, "updatedAt": "2026-12-19T14:00:00Z",
         "additions": 96, "deletions": 4, "changedFiles": 2, "reviewDecision": "APPROVED", "files": {"nodes": []}, "author": user("octocat"),
         "latestOpinionatedReviews": {"nodes": [{"state": "APPROVED", "author": {"login": "ada"}}]}},
    ]
    merge = {
        "mergeCommitAllowed": True, "squashMergeAllowed": True, "rebaseMergeAllowed": False, "viewerDefaultMergeMethod": "SQUASH",
        "viewerPermission": "WRITE",
        "pullRequest": {
            "mergeable": "MERGEABLE", "mergeStateStatus": "BLOCKED", "viewerCanMergeAsAdmin": False, "viewerCanUpdateBranch": True,
            "viewerCanClose": True, "viewerCanReopen": False, "viewerCanUpdate": True, "viewerCanEnableAutoMerge": True,
            "viewerCanDisableAutoMerge": False, "autoMergeRequest": None, "isMergeQueueEnabled": False, "mergeQueueEntry": None,
            "mergeHeadline": "Merge pull request #42 from ada/throttle-mutex", "mergeBody": pr["title"],
            "squashHeadline": pr["title"] + " (#42)", "squashBody": "* Guard the throttle with a mutex",
        },
    }
    contents = {"internal/launch/throttle.go": apply(THROTTLE_OLD, THROTTLE_PATCH)}
    fixture = {"viewer": "octocat", "inbox": inbox, "pr": pr, "timeline": timeline, "viewed": ["go.sum"], "merge": merge,
               "files": files, "contents": contents}

    os.makedirs(directory, exist_ok=True)
    with open(os.path.join(directory, "fixture.json"), "w") as out:
        json.dump(fixture, out, indent=1)

    # What the AI would have said, so the app has summaries, notes and groups without running Claude.
    said = {
        "internal/launch/throttle.go": ("risky", "Adds a mutex around the throttle's state and treats a zero timestamp as “never lit”, which changes when the first relight is allowed.",
                                        [(25, 25, "A zero time now always passes. Is a reset clock possible here?"), (13, 13, "New lock: every method touching last must take it.")]),
        "internal/launch/throttle_test.go": ("routine", "New test firing 64 goroutines at the throttle and expecting exactly one to be allowed.", []),
        "web/dashboard.js": ("important", "Passes a formatted countdown to the dashboard renderer.", [(8, 9, "render() gets a third argument; check its other callers.")]),
        "web/countdown.js": ("routine", "New helper that formats seconds to launch as T-minus text, or HOLD when unknown.", []),
        "docs/operations.md": ("trivial", "Renamed from docs/ops.md with no changes.", []),
        "web/assets/logo.png": ("trivial", "Binary image replaced.", []),
        "go.sum": ("trivial", "Checksum bump for the telemetry module.", []),
    }
    shas = {f["filename"]: f["sha"] for f in files}
    entries = {path: {"sha": shas[path], "analysis": {"category": category, "summary": summary,
                      "notes": [{"startLine": a, "endLine": b, "text": text} for a, b, text in notes]}}
               for path, (category, summary, notes) in said.items()}
    groups = [
        {"title": "Make the throttle safe for concurrent use", "description": "The mutex, the changed first-relight rule, and the test that covers them.",
         "files": ["internal/launch/throttle.go", "internal/launch/throttle_test.go"]},
        {"title": "Show the countdown on the dashboard", "description": "A formatting helper and the dashboard change that uses it.",
         "files": ["web/countdown.js", "web/dashboard.js"]},
        {"title": "Housekeeping", "description": "A renamed document, a new logo and a dependency checksum.",
         "files": ["docs/operations.md", "web/assets/logo.png", "go.sum"]},
    ]
    signature = hashlib.sha256("\n".join(sorted(f"{path}:{sha}" for path, sha in shas.items())).encode()).hexdigest()
    for kind, payload in (("analysis", {"promptVersion": ANALYSIS_PROMPT_VERSION, "headSHA": head, "entries": entries}),
                          ("groups", {"promptVersion": GROUPING_PROMPT_VERSION, "signature": signature, "groups": groups})):
        folder = os.path.join(directory, "data", kind)
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(folder, "acme_rocket_42.json"), "w") as out:
            json.dump(payload, out)
    print(os.path.join(directory, "fixture.json"))

if __name__ == "__main__":
    arguments = [argument for argument in sys.argv[1:] if argument != "--stack"]
    if len(arguments) != 1:
        sys.exit("Usage: make-fixture.py [--stack] <directory>")
    main(arguments[0])
