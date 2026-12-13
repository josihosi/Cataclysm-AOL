"""Download and independently verify an approved master run. Never rebuild a release."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from game import require
from monitor import digest
from report import EXTENSIONS, REFERENCE, SYSTEMS, collect, policy, read

REPO = "josihosi/Cataclysm-AOL"


def gh(*args):
    return subprocess.check_output(["gh", *map(str, args)], text=True, encoding="utf-8").strip()


def api(endpoint):
    return json.loads(gh("api", f"repos/{REPO}/{endpoint}"))


def eligible(run, head, receipt):
    require(run["path"] == ".github/workflows/release.yml" and run["event"] == "workflow_dispatch"
            and run["head_branch"] == "master" and run["head_repository"]["full_name"] == REPO,
            "only a manual master run of the established release workflow can be promoted")
    require(run["status"] == "completed" and run["conclusion"] == "success", "incomplete workflow")
    require(receipt["run"] == str(run["id"]) and receipt["verdict"] == "Ship"
            and receipt["commit"] == receipt["control"] == run["head_sha"] == head,
            "verdict and current master must match the approved run")
    require(receipt["baseline"] == REFERENCE["commit"] and receipt["policy"] == policy(),
            "run the reviewed release tooling from this release")
    require(set(receipt["assets"]) == set(SYSTEMS), "incomplete asset set")


def verified_files(root, receipt, tag):
    require(re.fullmatch(r"v[0-9]+\.[0-9]+\.[0-9]+", tag), "expected vMAJOR.MINOR.PATCH")
    require(tag != REFERENCE["tag"], "cannot replace reference")
    files = []
    for system in SYSTEMS:
        item = receipt["assets"][system]
        source = root / ("release-" + system) / item["name"]
        require(digest(source) == item["sha256"], f"{system} artifact mismatch")
        dest = root / f"CAOL-{tag}-{system}-{'universal' if system == 'macos' else 'x64'}.{EXTENSIONS[system]}"
        source.rename(dest)
        files.append(dest)
    sums = root / "SHA256SUMS.txt"
    sums.write_text("".join(f"{digest(path)}  {path.name}\n" for path in files), encoding="utf-8", newline="\n")
    return [*files, sums]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("run", type=int)
    parser.add_argument("--tag", required=True)
    parser.add_argument("--title", required=True)
    parser.add_argument("--notes", required=True, type=Path)
    parser.add_argument("--approve", help="Only after explicit approval of the preview digest")
    args = parser.parse_args()
    require(args.notes.read_text(encoding="utf-8").strip(), "release notes cannot be empty")
    run = api(f"actions/runs/{args.run}")
    head = api("git/ref/heads/master")["object"]["sha"]
    with tempfile.TemporaryDirectory(prefix="qa-") as tmp:
        root = Path(tmp)
        for name in ["qualification-report", "native-stable", "native-candidate",
                     *(a+"-"+s for a in ("release", "qa") for s in SYSTEMS)]:
            gh("run", "download", args.run, "--repo", REPO, "--name", name, "--dir", root/name)
        receipt = read(root / "qualification-report/report.json")
        eligible(run, head, receipt)
        require(gh("variable", "get", "CAOL_QUALIFICATION_SHA256", "--repo", REPO) == policy(),
                "qualification policy approval changed")
        import os
        os.environ.update(GITHUB_RUN_ID=str(args.run), GITHUB_SHA=head, GITHUB_REF="refs/heads/master")
        checked = collect(root, head, receipt["build"], receipt["jobs"], policy())
        require(checked["verdict"] == "Ship" and checked["assets"] == receipt["assets"]
                and checked["known"] == receipt["known"], "independent replay of the verdict failed")
        files = verified_files(root, receipt, args.tag)
        notes = root / "notes.md"
        shutil.copyfile(args.notes, notes)
        payload = [args.tag, args.title, str(args.run), head, policy(), digest(notes), digest(files[-1])]
        approval = hashlib.sha256(json.dumps(payload).encode()).hexdigest()
        print(head, args.tag, args.title, notes.read_text(encoding="utf-8"), files[-1].read_text(), sep="\n")
        print("Approval digest", approval)
        if args.approve is None:
            return
        require(args.approve == approval, "approved digest does not match preview")
        require(api("git/ref/heads/master")["object"]["sha"] == head, "master advanced after review")
        require(not gh("api", f"repos/{REPO}/git/matching-refs/tags/{args.tag}", "--jq",
                       f'.[] | select(.ref=="refs/tags/{args.tag}") | .ref'), "tag already exists")
        subprocess.run(["gh", "release", "create", args.tag, "--repo", REPO, "--target", head,
                        "--title", args.title, "--notes-file", str(notes), *map(str, files)], check=True)


if __name__ == "__main__":
    main()
