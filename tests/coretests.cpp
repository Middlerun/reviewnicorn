#include "analysis.h"
#include "codeowners.h"
#include "diff.h"
#include "highlighter.h"
#include "models.h"

#include <QtTest>

using Kind = DiffLine::Kind;

namespace {

PRFile makeFile(const QString &path, const QString &patch = {}, const QString &sha = QStringLiteral("s")) {
    PRFile file;
    file.path = path;
    file.status = QStringLiteral("modified");
    file.sha = sha;
    file.hunks = DiffParser::parse(patch);
    file.hasPatch = !patch.isEmpty();
    return file;
}

template <typename T, typename F>
auto mapped(const QList<T> &list, F f) {
    QList<decltype(f(list.first()))> out;
    for (const T &item : list) out.append(f(item));
    return out;
}

using Gap = std::optional<QPair<int, int>>;

QList<Gap> gaps(const PRFile &file) {
    return mapped(file.hunks, [](const DiffHunk &hunk) { return hunk.gapAbove; });
}

QStringList lineTexts(const QList<DiffLine> &lines) {
    QStringList out;
    for (const DiffLine &line : lines) out.append(line.text);
    return out;
}

} // namespace

class CoreTests : public QObject {
    Q_OBJECT

    // A twelve-line file where line 5 was changed and line 10 was added.
    PRFile contextFile() const {
        return makeFile("a.swift", "@@ -4,3 +4,3 @@\n l4\n-old5\n+new5\n l6\n@@ -9,1 +9,2 @@\n l9\n+l10");
    }

    FileText contextText() const {
        QStringList lines;
        for (int i = 1; i <= 12; i++) lines.append(i == 5 ? QStringLiteral("new5") : QStringLiteral("l%1").arg(i));
        return FileText(lines.join(u'\n') + u'\n', "a.swift");
    }

private slots:
    void parsesHunksAndLineNumbers() {
        const QString patch = "@@ -10,4 +10,5 @@ func example() { -x +y\n context\n-removed\n+added one\n+added two\n tail\n"
                              "\\ No newline at end of file\n@@ -40,2 +41,2 @@\n-old\n+new\n same";
        const auto hunks = DiffParser::parse(patch);
        QCOMPARE(hunks.size(), 2);
        const auto lines = hunks[0].lines;
        QCOMPARE(mapped(lines, [](const DiffLine &l) { return l.kind; }),
                 (QList<Kind>{Kind::Context, Kind::Deletion, Kind::Addition, Kind::Addition, Kind::Context}));
        QCOMPARE(mapped(lines, [](const DiffLine &l) { return l.oldLine; }), (QList<int>{10, 11, 0, 0, 12}));
        QCOMPARE(mapped(lines, [](const DiffLine &l) { return l.newLine; }), (QList<int>{10, 0, 11, 12, 13}));
        QCOMPARE(lines[1].anchor()->first, DiffSide::Left);
        QCOMPARE(lines[1].anchor()->second, 11);
        QCOMPARE(lines[2].anchor()->first, DiffSide::Right);
        QCOMPARE(mapped(hunks[1].lines, [](const DiffLine &l) { return l.oldLine; }), (QList<int>{40, 0, 41}));
        QCOMPARE(mapped(hunks[1].lines, [](const DiffLine &l) { return l.newLine; }), (QList<int>{0, 41, 42}));
    }

    void parsesPRReferences() {
        const PRRef expected{"octo", "hello-world", 42};
        QCOMPARE(PRRef::parse("https://github.com/octo/hello-world/pull/42/files"), expected);
        QCOMPARE(PRRef::parse(" octo/hello-world#42 "), expected);
        QCOMPARE(PRRef::parse("octo/hello-world/42"), expected);
        QVERIFY(!PRRef::parse("not a pr"));
        QVERIFY(!PRRef::parse("../..#1"));
        QVERIFY(!PRRef::parse("octo/..#1"));
        QVERIFY(!PRRef::parse("octo/repo#0"));
        QVERIFY(PRRef::parse("octo/.github#1").has_value());
    }

    void lineKeysSurviveEncoding() {
        const LineKey key{"src/a|b.ts", DiffSide::Left, 12};
        QCOMPARE(LineKey::decode(key.encoded()), key);
        QVERIFY(!LineKey::decode("nonsense"));
    }

    void batchesRespectFileLimit() {
        QList<PRFile> files;
        for (int i = 0; i < 65; i++) files.append(makeFile(QStringLiteral("f%1.swift").arg(i), "@@ -1 +1 @@\n+x"));
        const auto batches = Analysis::batches(files);
        QCOMPARE(mapped(batches, [](const QList<PRFile> &b) { return int(b.size()); }), (QList<int>{30, 30, 5}));
        QCOMPARE(files[0].patchText(), QStringLiteral("@@ -1 +1 @@\n     1 +x"));
    }

    void splitRowsPairDeletionsWithAdditions() {
        const PRFile file = makeFile("a.ts", "@@ -1,3 +1,5 @@\n ctx\n-old\n+new1\n+new2\n tail\n+end");
        const auto pairs = splitPairs(file.hunks[0]);
        auto text = [](const std::optional<DiffLine> &line) { return line ? line->text : QStringLiteral("<none>"); };
        QCOMPARE(mapped(pairs, [&](const SplitPair &p) { return text(p.left); }), (QStringList{"ctx", "old", "<none>", "tail", "<none>"}));
        QCOMPARE(mapped(pairs, [&](const SplitPair &p) { return text(p.right); }), (QStringList{"ctx", "new1", "new2", "tail", "end"}));
    }

    void detectsTestFiles() {
        for (const char *path : {"src/a.test.ts", "pkg/__tests__/client.ts", "tests/unit/x.py", "app/foo_spec.rb", "Tests/FooTests.swift", "test_utils.py"}) {
            QVERIFY2(makeFile(path).isTest(), path);
        }
        for (const char *path : {"src/latest.ts", "src/contest/index.ts", "apps/jobs/config.ts", "attestation.swift"}) {
            QVERIFY2(!makeFile(path).isTest(), path);
        }
    }

    void commentsAreNotTokenised() {
        auto colours = [](const QString &text, const QString &language, bool inside = false) {
            QSet<int> kinds;
            for (const auto &span : Highlighter::highlight(text, language, inside)) kinds.insert(int(span.token));
            return kinds.size();
        };
        // One colour throughout: the apostrophe and keywords don't start strings or keywords.
        QCOMPARE(colours("/** How one kit's order ended, for the person as a guest */", "ts"), 1);
        QCOMPARE(colours("   * it's used for retries, as before", "ts"), 1);
        QCOMPARE(colours("still inside, don't stop for anything", "ts", true), 1);
        QCOMPARE(colours("// it's for the person", "swift"), 1);
        QVERIFY(colours("const a = 'x' /* note */", "ts") > 2);

        QVERIFY(Highlighter::endsInBlockComment("const a = 1 /* start", "ts", false));
        QVERIFY(!Highlighter::endsInBlockComment("end */ const b = 2", "ts", true));
        QVERIFY(!Highlighter::endsInBlockComment("const s = '/* not a comment'", "ts", false));

        const auto hunks = DiffParser::parse("@@ -1,3 +1,4 @@\n /*\n+ don't for\n  */\n code", "a.ts");
        QCOMPARE(mapped(hunks[0].lines, [](const DiffLine &l) { return l.startsInBlockComment; }), (QList<bool>{false, true, true, false}));
    }

    void codeOwnersMatching() {
        const CodeOwners owners(
            "# comment\n"
            "*               @org/everyone\n"
            "*.md            @docs\n"
            "/apps/web/      @org/web\n"
            "docs/*          @org/docs\n"
            "packages/**/api @org/api\n"
            "generated/\n"
            "/build/out.js   @me\n");
        QCOMPARE(owners.owners("src/main.ts"), QStringList{"@org/everyone"});
        QCOMPARE(owners.owners("a/b/README.md"), QStringList{"@docs"});
        QCOMPARE(owners.owners("apps/web/src/index.ts"), QStringList{"@org/web"});
        QCOMPARE(owners.owners("other/apps/web/x.ts"), QStringList{"@org/everyone"}); // rooted pattern
        QCOMPARE(owners.owners("docs/guide.txt"), QStringList{"@org/docs"});
        QCOMPARE(owners.owners("docs/deep/guide.txt"), QStringList{"@org/everyone"}); // direct children only
        QCOMPARE(owners.owners("packages/a/b/api/handler.ts"), QStringList{"@org/api"});
        QCOMPARE(owners.owners("packages/api/handler.ts"), QStringList{"@org/api"});
        QCOMPARE(owners.owners("x/generated/file.ts"), QStringList{}); // last match names nobody
        QCOMPARE(owners.owners("build/out.js"), QStringList{"@me"});
        QCOMPARE(owners.specificOwners("src/main.ts"), QStringList{}); // only the catch-all matches
        QCOMPARE(owners.specificOwners("apps/web/src/index.ts"), QStringList{"@org/web"});
    }

    void outstandingCodeOwners() {
        const CodeOwners owners(
            "*        @org/everyone\n"
            "/api/    @org/platform @alice\n"
            "/web/    @org/web\n"
            "/docs/   @bob\n");
        const QStringList paths{"api/a.ts", "web/b.ts", "docs/c.md", "misc.txt"};
        const QHash<QString, QSet<QString>> teams{
            {"org/platform", {"carol"}}, {"org/web", {"dave"}}, {"org/everyone", {"alice", "carol", "dave", "erin"}}};

        // Nobody has approved: every owner is outstanding.
        QCOMPARE(owners.outstandingOwners(paths, {}, teams), (QSet<QString>{"@org/platform", "@alice", "@org/web", "@bob", "@org/everyone"}));
        // Alice approving covers /api/ for her co-owner team too, and the catch-all through her team.
        QCOMPARE(owners.outstandingOwners(paths, {"alice"}, teams), (QSet<QString>{"@org/web", "@bob"}));
        // A team member's approval covers that team's files.
        QCOMPARE(owners.outstandingOwners(paths, {"dave", "bob"}, teams), (QSet<QString>{"@org/platform", "@alice"}));
    }

    void notePins() {
        const PRFile file = makeFile("x.ts", "@@ -10,3 +10,4 @@\n a\n-b\n+c\n+d\n e");
        const FileNote inside{12, 13, "in"}, outside{90, 95, "out"};
        const auto pins = file.notePins({inside, outside});
        QCOMPARE(pins.value(12), QList<FileNote>{inside});
        QCOMPARE(pins.value(13), QList<FileNote>{outside});
        QVERIFY(file.patchText().contains("    11 +c"));
        QVERIFY(file.patchText().contains("       -b"));
    }

    void intralineChanges() {
        auto parts = [](const QString &text, const QList<QPair<int, int>> &ranges) {
            QStringList out;
            for (const auto &range : ranges) out.append(text.mid(range.first, range.second));
            return out;
        };
        const QString oldText = "const total = items.length;", newText = "const total = items.count + 1;";
        const auto change = IntralineDiff::changes(oldText, newText);
        QCOMPARE(parts(oldText, change.oldRanges), QStringList{"length"});
        QCOMPARE(parts(newText, change.newRanges), QStringList{"count + 1"});

        // A pure insertion marks only the new side.
        const auto added = IntralineDiff::changes("foo()", "foo(bar, baz)");
        QVERIFY(added.oldRanges.isEmpty());
        QCOMPARE(parts("foo(bar, baz)", added.newRanges), QStringList{"bar, baz"});

        // A rewritten line gets no part highlighting.
        const auto rewritten = IntralineDiff::changes("return fetchUser(id)", "throw new Error(message)");
        QVERIFY(rewritten.oldRanges.isEmpty() && rewritten.newRanges.isEmpty());

        // Deletions pair with the additions that follow them; unpaired lines stay unmarked.
        const auto hunk = DiffParser::parse("@@ -1,2 +1,3 @@\n-let a = 1\n-let b = 2\n+let a = 10\n+let b = 2\n+let c = 3")[0];
        QCOMPARE(mapped(hunk.lines, [](const DiffLine &l) { return int(l.changed.size()); }), (QList<int>{1, 0, 1, 0, 0}));
    }

    void highlighterKeepsText() {
        auto rebuilt = [](const QString &line, const QString &language) {
            QString out;
            int expected = 0;
            for (const auto &span : Highlighter::highlight(line, language)) {
                if (span.start != expected) return QStringLiteral("<gap>");
                out += line.mid(span.start, span.length);
                expected = span.start + span.length;
            }
            return out;
        };
        const QString line = R"(let url = "http://example.com" // note 42)";
        QCOMPARE(rebuilt(line, "swift"), line);
        QCOMPARE(rebuilt("x = 'unterminated", "py"), QStringLiteral("x = 'unterminated"));
    }

    void lineSets() {
        LineSet set;
        set.insert(5, 7);
        set.insert(1, 2);
        set.insert(8, 9);   // touches 5-7
        set.insert(20, 20);
        QCOMPARE(set.within(1, 100), (QList<QPair<int, int>>{{1, 2}, {5, 9}, {20, 20}}));
        QCOMPARE(set.within(6, 8), (QList<QPair<int, int>>{{6, 8}}));
        set.insert(3, 19);
        QCOMPARE(set.within(1, 100), (QList<QPair<int, int>>{{1, 20}}));
    }

    void gapsAroundHunksBeforeContentsAreKnown() {
        const PRFile shown = contextFile().revealing(LineSet(), nullptr);
        QCOMPARE(gaps(shown), (QList<Gap>{qMakePair(1, 3), qMakePair(7, 8)}));
        QCOMPARE(shown.tail, (DiffTail{11, std::nullopt}));
    }

    void revealingContextNumbersLinesAndJoinsHunks() {
        const FileText text = contextText();
        QCOMPARE(text.lines.size(), 12);

        // Two lines above the first hunk: they join it, and one line stays hidden above.
        PRFile shown = contextFile().revealing(LineSet(2, 3), &text);
        QCOMPARE(shown.hunks.size(), 2);
        QCOMPARE(shown.hunks[0].gapAbove, qMakePair(1, 1));
        QCOMPARE(lineTexts(shown.hunks[0].lines.first(2)), (QStringList{"l2", "l3"}));
        QCOMPARE(shown.hunks[0].lines[0].oldLine, 2);
        QCOMPARE(shown.hunks[0].lines[1].oldLine, 3);
        QVERIFY2(!shown.hunks[0].lines[0].anchor(), "revealed lines can't take comments");
        QVERIFY(shown.hunks[0].lines[2].anchor());
        QCOMPARE(shown.tail, (DiffTail{11, 12}));

        // Below the last hunk the old numbering is one behind, because of the added line.
        shown = contextFile().revealing(LineSet(11, 12), &text);
        QVERIFY(!shown.tail);
        const auto last = shown.hunks[1].lines.last(2);
        QCOMPARE(last[0].newLine, 11);
        QCOMPARE(last[1].newLine, 12);
        QCOMPARE(last[0].oldLine, 10);
        QCOMPARE(last[1].oldLine, 11);

        // Everything revealed: one hunk holding the whole file plus the removed line.
        shown = contextFile().revealing(LineSet(1, 12), &text);
        QCOMPARE(shown.hunks.size(), 1);
        QVERIFY(!shown.hunks[0].gapAbove);
        QCOMPARE(shown.hunks[0].lines.size(), 13);
        QList<int> newLines;
        QSet<QString> ids;
        for (const DiffLine &line : shown.hunks[0].lines) {
            if (line.newLine > 0) newLines.append(line.newLine);
            ids.insert(line.id());
        }
        QCOMPARE(newLines, (QList<int>{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12}));
        QCOMPARE(ids.size(), 13);
    }

    void revealedLinesInTheMiddleOfAGapStandAlone() {
        const PRFile file = makeFile("a.swift", "@@ -9,1 +9,2 @@\n l9\n+l10");
        QStringList lines;
        for (int i = 1; i <= 10; i++) lines.append(QStringLiteral("l%1").arg(i));
        const FileText text(lines.join(u'\n'), "a.swift");
        const PRFile shown = file.revealing(LineSet(4, 5), &text);
        QCOMPARE(gaps(shown), (QList<Gap>{qMakePair(1, 3), qMakePair(6, 8)}));
        QCOMPARE(lineTexts(shown.hunks[0].lines), (QStringList{"l4", "l5"}));
    }

    void ignoringWhitespace() {
        // The first hunk only re-indents; the second re-indents one line and really changes another.
        const QString patch = "@@ -1,2 +1,2 @@\n-a = 1\n-b = 2\n+  a = 1\n+  b =  2\n@@ -10,2 +10,2 @@\n-c = 3\n-d = 4\n+\tc = 3\n+d = 5";
        const PRFile shown = makeFile("a.py", patch).ignoringWhitespace();
        QCOMPARE(shown.hunks.size(), 1);
        QCOMPARE(mapped(shown.hunks[0].lines, [](const DiffLine &l) { return l.kind; }),
                 (QList<Kind>{Kind::Context, Kind::Deletion, Kind::Addition}));
        QCOMPARE(lineTexts(shown.hunks[0].lines), (QStringList{"\tc = 3", "d = 4", "d = 5"}));
        QCOMPARE(shown.hunks[0].lines[0].oldLine, 10);
        QCOMPARE(shown.hunks[0].lines[0].newLine, 10);

        // With the first hunk gone, its lines are ordinary hidden lines above the second.
        QCOMPARE(shown.revealing(LineSet(), nullptr).hunks[0].gapAbove, qMakePair(1, 9));
    }

    void tidyingGroups() {
        const QList<FileGroup> groups{
            {" Types ", " The new shapes. ", {"a.ts", "ghost.ts", "b.ts"}},
            {"Only ghosts", "", {"nope.ts"}},
            {"", "", {"b.ts", "c.ts"}},
        };
        // Unknown paths go, a file stays in the first group that named it, and empty groups disappear.
        QCOMPARE(Grouping::tidy(groups, {"a.ts", "b.ts", "c.ts", "d.ts"}),
                 (QList<FileGroup>{{"Types", "The new shapes.", {"a.ts", "b.ts"}}, {"Untitled", "", {"c.ts"}}}));
    }

    void analysisCacheRoundTrip() {
        QTemporaryDir dir;
        qputenv("REVIEWNICORN_DATA_DIR", dir.path().toUtf8());
        const PRRef ref{"octo", "hello", 7};
        AnalysisCache::Stored stored;
        stored.promptVersion = Analysis::promptVersion;
        stored.headSHA = "abc";
        stored.entries.insert("a.ts", {"s1", FileAnalysis{FileCategory::Risky, "Summary.", {FileNote{3, 4, "Look here"}}}});
        AnalysisCache::save(ref, stored);
        const auto loaded = AnalysisCache::load(ref);
        QVERIFY(loaded);
        QCOMPARE(loaded->headSHA, QStringLiteral("abc"));
        QCOMPARE(loaded->entries.value("a.ts").sha, QStringLiteral("s1"));
        QCOMPARE(loaded->entries.value("a.ts").analysis.category, FileCategory::Risky);
        QCOMPARE(loaded->entries.value("a.ts").analysis.notes, (QList<FileNote>{{3, 4, "Look here"}}));

        GroupCache::save(ref, "sig", {{"Types", "Shapes.", {"a.ts"}}});
        const auto groups = GroupCache::load(ref);
        QVERIFY(groups);
        QCOMPARE(groups->signature, QStringLiteral("sig"));
        QCOMPARE(groups->groups, (QList<FileGroup>{{"Types", "Shapes.", {"a.ts"}}}));
        AnalysisCache::clear(ref);
        QVERIFY(!AnalysisCache::load(ref));
        qunsetenv("REVIEWNICORN_DATA_DIR");
    }

    void readsTheModelsAnalysis() {
        const QJsonDocument answer = QJsonDocument::fromJson(R"({"files":[
            {"path":"a.ts","category":"risky","summary":"New check.","notes":[
                {"startLine":5,"endLine":3,"text":" one "},{"startLine":0,"endLine":1,"text":"bad line"},
                {"startLine":9,"endLine":9,"text":"two"},{"startLine":12,"endLine":12,"text":"three"}]},
            {"path":"other.ts","category":"trivial","summary":"Not asked for."},
            {"path":"b.ts","category":"nonsense","summary":"Unknown category."}]})");
        const auto result = Analysis::parse(answer.object(), {makeFile("a.ts"), makeFile("b.ts")});
        QCOMPARE(result.size(), 1);
        QCOMPARE(result.value("a.ts").summary, QStringLiteral("New check."));
        // A backwards range is straightened, a note with no line is dropped, and only two are kept.
        QCOMPARE(result.value("a.ts").notes, (QList<FileNote>{{5, 5, "one"}, {9, 9, "two"}}));
    }
};

QTEST_GUILESS_MAIN(CoreTests)
#include "coretests.moc"
