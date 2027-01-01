"""Keep CI and release automation wired to the real C++/Qt6 packaging commands."""

from __future__ import annotations

import unittest
from pathlib import Path

import yaml

REPO_ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS = REPO_ROOT / ".github" / "workflows"
PACKAGE_FORMATS = {"deb", "rpm", "snap", "flatpak"}


def _workflow(name: str) -> dict:
    return yaml.safe_load((WORKFLOWS / name).read_text(encoding="utf-8"))


def _triggers(workflow: dict) -> dict:
    """Return the `on:` block; YAML 1.1 parses the key as the boolean True."""
    return workflow.get("on", workflow.get(True))


def _commands(job: dict) -> str:
    return "\n".join(
        step.get("run", "")
        for step in job.get("steps", [])
        if isinstance(step, dict)
    )


class CiWorkflowsTest(unittest.TestCase):
    def test_ci_lint_runs_metadata_purity_and_repo_checks(self):
        commands = _commands(_workflow("ci.yml")["jobs"]["lint"])

        self.assertIn("scripts/check_versions.py", commands)
        self.assertIn("appstreamcli", commands)
        self.assertIn("desktop-file-validate", commands)
        self.assertIn("unittest discover -s tests/repo", commands)

    def test_ci_runs_the_qt_64_baseline(self):
        job = _workflow("ci.yml")["jobs"]["qt64"]
        commands = _commands(job)

        self.assertEqual(job["runs-on"], "ubuntu-24.04")
        uses = [
            step.get("uses")
            for step in job.get("steps", [])
            if isinstance(step, dict) and step.get("uses")
        ]
        self.assertIn("./.github/actions/install-qt-toolchain", uses)
        self.assertIn("cmake --preset", commands)
        self.assertIn("cmake --build --preset", commands)
        self.assertIn("ctest --preset", commands)

    def test_ci_runs_modern_fedora_build(self):
        job = _workflow("ci.yml")["jobs"]["build-fedora"]
        commands = _commands(job)

        self.assertEqual(job["container"]["image"], "fedora:42")
        self.assertIn("cmake --preset release", commands)
        self.assertIn("ctest --preset release", commands)

    def test_ci_builds_packages_on_pull_requests_only(self):
        job = _workflow("ci.yml")["jobs"]["packages"]

        self.assertEqual(job["uses"], "./.github/workflows/package.yml")
        self.assertIn("pull_request", job["if"])

    def test_package_workflow_covers_every_format(self):
        workflow = _workflow("package.yml")

        self.assertTrue(PACKAGE_FORMATS <= set(workflow["jobs"]))
        self.assertIn("workflow_call", _triggers(workflow))

    def test_package_workflow_uses_the_makefile_targets(self):
        jobs = _workflow("package.yml")["jobs"]

        self.assertIn("make deb", _commands(jobs["deb"]))
        self.assertIn("make rpm", _commands(jobs["rpm"]))

    def test_package_workflow_rpm_excludes_debug_subpackages(self):
        rpm_job = _workflow("package.yml")["jobs"]["rpm"]
        collect_steps = [
            step
            for step in rpm_job["steps"]
            if isinstance(step, dict) and step.get("name") == "Collect the package"
        ]
        self.assertEqual(len(collect_steps), 1)
        run_script = collect_steps[0]["run"]
        self.assertIn("*-debuginfo-*.rpm", run_script)
        self.assertIn("*-debugsource-*.rpm", run_script)

    def test_snap_workflows_use_matching_snapcraft_channel(self):
        package_snap = _workflow("package.yml")["jobs"]["snap"]
        publish_snap = _workflow("snap-publish.yml")["jobs"]["build-and-publish"]

        for job in (package_snap, publish_snap):
            channels = [
                step.get("with", {}).get("snapcraft-channel")
                for step in job.get("steps", [])
                if isinstance(step, dict)
                and isinstance(step.get("with"), dict)
                and "snapcraft-channel" in step["with"]
            ]
            self.assertEqual(channels, ["9.x/stable"])

    def test_snap_publish_triggers_on_manual_dispatch_only(self):
        workflow = _workflow("snap-publish.yml")
        triggers = _triggers(workflow)

        self.assertIn("workflow_dispatch", triggers)
        self.assertNotIn("push", triggers)
        self.assertNotIn("release", triggers)
        self.assertEqual(
            triggers["workflow_dispatch"]["inputs"]["channel"]["options"],
            ["edge", "beta", "candidate", "stable"],
        )

        steps = workflow["jobs"]["build-and-publish"]["steps"]
        publish_steps = [
            step
            for step in steps
            if isinstance(step, dict)
            and step.get("uses") == "snapcore/action-publish@v1"
        ]
        self.assertEqual(len(publish_steps), 1)
        self.assertEqual(
            publish_steps[0]["env"]["SNAPCRAFT_STORE_CREDENTIALS"],
            "${{ secrets.SNAPCRAFT_STORE_CREDENTIALS }}",
        )

    def test_flatpak_workflow_references_the_real_manifest(self):
        job = _workflow("package.yml")["jobs"]["flatpak"]
        inputs = [
            step.get("with", {})
            for step in job["steps"]
            if isinstance(step, dict) and "with" in step
        ]
        manifests = [
            value["manifest-path"] for value in inputs if "manifest-path" in value
        ]

        self.assertEqual(manifests, ["packaging/flatpak/io.github.atrtuun.washi.yml"])
        self.assertTrue((REPO_ROOT / manifests[0]).is_file())

    def test_release_runs_on_version_tags(self):
        triggers = _triggers(_workflow("release.yml"))

        self.assertEqual(triggers["push"]["tags"], ["v*"])

    def test_release_verifies_the_tag_before_publishing(self):
        workflow = _workflow("release.yml")

        verify = _commands(workflow["jobs"]["verify"])
        self.assertIn("scripts/check_versions.py", verify)
        self.assertIn("scripts/check_release_tag.py", verify)

        publish = workflow["jobs"]["publish"]
        self.assertEqual(publish["permissions"]["contents"], "write")
        self.assertEqual(set(publish["needs"]), {"verify", "test", "packages"})

    def test_release_publish_sets_gh_repo_without_checkout(self):
        publish_job = _workflow("release.yml")["jobs"]["publish"]
        release_steps = [
            step
            for step in publish_job["steps"]
            if isinstance(step, dict) and "gh release create" in step.get("run", "")
        ]
        self.assertEqual(len(release_steps), 1)
        env = release_steps[0].get("env", {})
        self.assertEqual(env.get("GH_TOKEN"), "${{ github.token }}")
        self.assertEqual(env.get("GH_REPO"), "${{ github.repository }}")

    def test_release_reuses_the_package_workflow(self):
        packages = _workflow("release.yml")["jobs"]["packages"]

        self.assertEqual(packages["uses"], "./.github/workflows/package.yml")

    def test_release_publishes_snap_to_stable_after_github_release(self):
        jobs = _workflow("release.yml")["jobs"]
        self.assertIn("publish-snap", jobs)

        publish_snap = jobs["publish-snap"]
        needs = publish_snap["needs"]
        needs_list = [needs] if isinstance(needs, str) else list(needs)
        self.assertIn("publish", needs_list)

        steps = [step for step in publish_snap["steps"] if isinstance(step, dict)]
        download_steps = [
            step
            for step in steps
            if step.get("uses") == "actions/download-artifact@v8"
        ]
        self.assertEqual(len(download_steps), 1)
        self.assertEqual(download_steps[0]["with"]["name"], "snap-package")

        publish_steps = [
            step
            for step in steps
            if step.get("uses") == "snapcore/action-publish@v1"
        ]
        self.assertEqual(len(publish_steps), 1)
        self.assertEqual(publish_steps[0]["with"]["release"], "stable")
        self.assertEqual(
            publish_steps[0]["env"]["SNAPCRAFT_STORE_CREDENTIALS"],
            "${{ secrets.SNAPCRAFT_STORE_CREDENTIALS }}",
        )

    def test_local_workflow_and_action_references_exist(self):
        for path in WORKFLOWS.glob("*.yml"):
            workflow = yaml.safe_load(path.read_text(encoding="utf-8"))
            for job in workflow["jobs"].values():
                target = job.get("uses")
                if target and target.startswith("./.github/workflows/"):
                    self.assertTrue(
                        (REPO_ROOT / target).is_file(), f"{path.name}: {target}"
                    )
                for step in job.get("steps", []):
                    if isinstance(step, dict):
                        step_uses = step.get("uses", "")
                        if step_uses.startswith("./.github/actions/"):
                            self.assertTrue(
                                (REPO_ROOT / step_uses / "action.yml").is_file(),
                                f"{path.name}: {step_uses}",
                            )


if __name__ == "__main__":
    unittest.main()
