import unittest
from unittest.mock import patch

import review


class ReviewTest(unittest.TestCase):
    def setUp(self):
        self.key = "012345abcdef"
        self.resume = "crit resume " + self.key
        self.link = "http://127.0.0.1:61000/#crit-" + self.key
        self.task = {"id": "TASK-0042", "references": ["issues/0042.md"]}
        self.edit = self.enterContext(patch("review.subprocess.run"))

    def test_open_only_adds_session_and_link(self):
        review.update(self.task, self.key, self.link)
        self.edit.assert_called_once_with(
            ["backlog", "task", "edit", "TASK-0042", "--add-ref", self.resume, "--add-ref", self.link],
            check=True,
        )

    def test_resume_only_replaces_the_old_link(self):
        self.task["references"].extend([self.resume, self.link])
        review.update(self.task, self.key, self.link)
        self.edit.assert_not_called()
        new = self.link.replace("61000", "62000")
        review.update(self.task, self.key, new)
        self.edit.assert_called_once_with(
            ["backlog", "task", "edit", "TASK-0042", "--remove-ref", self.link, "--add-ref", new],
            check=True,
        )

    def test_close_leaves_the_id_and_unrelated_links(self):
        self.task["references"].extend([self.resume, self.link, "http://127.0.0.1:61000/"])
        review.update(self.task, self.key)
        self.edit.assert_called_once_with(
            ["backlog", "task", "edit", "TASK-0042", "--remove-ref", self.link], check=True
        )
        self.task["references"].remove(self.link)
        review.update(self.task, self.key)
        self.assertEqual(self.edit.call_count, 1)

    def test_reject_conflicting_session(self):
        self.task["references"].append(self.resume)
        with self.assertRaises(ValueError):
            review.update(self.task, "aaaa0000bbbb")
        self.edit.assert_not_called()

    def test_old_launcher_cannot_stop_a_new_port(self):
        info = {
            "review_file": f"reviews/{self.key}/review.json",
            "branch": "display",
            "daemon": {"running": True, "port": 62000},
        }
        with patch("review.status", return_value=info):
            review.stop(".", self.key, 61000)
            self.edit.assert_not_called()
            review.stop(".", self.key, 62000)
            self.edit.assert_called_once_with(["crit", "stop"], cwd=".", check=True)


if __name__ == "__main__":
    unittest.main()
