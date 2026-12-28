"""Tests of the builds of a query of scripts/custom_build.py (the FIFO
beam.com: GET /beam.com?QUERY). Run: python3 -I tests/custom_build_test.py"""

import contextlib
import datetime
import hashlib
import io
import importlib.util
import os
import re
import subprocess
import tempfile
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
SPEC = importlib.util.spec_from_file_location(
    "custom_build", os.path.join(HERE, "..", "scripts", "custom_build.py"))
cb = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(cb)


def url(lines):
    """The URL and the input query of LINES, as the FIFO makes them."""
    return f"q.{cb.query_hash(lines)}", "".join(f"{line}&" for line in lines)


def inputs(lines):
    return cb.url_inputs(*url(lines))


def build_settings(lines):
    u, q = url(lines)
    return cb.settings(cb.dispatch({"INPUT_URL": u, "INPUT_QUERY": q}))


class QueryHash(unittest.TestCase):
    def test_the_hash_of_sort_and_sha256sum(self):
        # The FIFO: printf %s "$query" | sed ... | sort | sha256sum | cut -c1-32
        lines = ["hex: 1", "apps: mnesia", "nifs : vix"]
        text = "".join(f"{line}\n" for line in lines)
        out = subprocess.run(["sh", "-c", "LC_ALL=C sort | sha256sum | cut -c1-32"],
                             input=text, capture_output=True, text=True, check=True)
        self.assertEqual(out.stdout.strip(), cb.query_hash(sorted(lines)))
        self.assertEqual(cb.query_hash(["a: 1"]),
                         hashlib.sha256(b"a: 1\n").hexdigest()[:32])

    def test_a_query_with_another_hash_fails(self):
        _, q = url(["hex: 1"])
        with self.assertRaisesRegex(SystemExit, "hash"):
            cb.url_inputs("q." + "0" * 32, q)

    def test_the_url_names_the_kind(self):
        with self.assertRaisesRegex(SystemExit, "Only a URL q.HASH"):
            cb.url_inputs("plus.vix", "hex: 1&")
        with self.assertRaisesRegex(SystemExit, "1 to 60 fields"):
            cb.url_inputs("q." + "0" * 32, "")


class ShortNames(unittest.TestCase):
    def test_a_field_that_is_not_there_keeps_its_default(self):
        env = inputs(["hex: 1"])
        self.assertEqual(env, dict(cb.URL_DEFAULTS, INPUT_HEX="1"))

    def test_each_short_field(self):
        env = inputs(["apps: mnesia,os_mon", "elixir_version: 1.20.5", "jit: 0",
                      "nifs : vix,rusty_csv", "omit: ssh", "otp_version: 29.1.2",
                      "rebar3: 1", "sqlite: 0", "wasm: 0"])
        self.assertEqual(env["INPUT_APPS"], "mnesia os_mon")
        self.assertEqual((env["INPUT_ELIXIR"], env["INPUT_ELIXIR_VERSION"]), ("", "1.20.5"))
        self.assertEqual(env["INPUT_JIT"], "0")
        self.assertEqual(env["INPUT_NIFS"], "vix rusty_csv")
        self.assertEqual(env["INPUT_KEEP"].split(),
                         ["keep"] + [a for a in cb.OMITTABLE if a != "ssh"])
        self.assertEqual(env["INPUT_OTP_VERSION"], "29.1.2")
        self.assertEqual((env["INPUT_REBAR3"], env["INPUT_SQLITE"], env["INPUT_WASM"]),
                         ("1", "0", "0"))

    def test_nifs_plus_and_nifs_only(self):
        self.assertEqual(inputs(["nifs+: vix"])["INPUT_NIFS"], "vix")
        self.assertEqual(inputs(["nifs : vix-gif"])["INPUT_NIFS"], "vix-gif vix")
        self.assertEqual(inputs(["nifs: vix,exqlite"])["INPUT_NIFS"], "default vix exqlite")
        with self.assertRaisesRegex(SystemExit, "not both"):
            inputs(["nifs : vix", "nifs: rusty_csv"])

    def test_no_elixir(self):
        for value in ("", "none"):
            env = build_settings([f"elixir_version: {value}"])
            self.assertEqual((env["ELIXIR"], env["EXTRA_NIFS"]), ("0", ""))

    def test_the_settings_of_a_query(self):
        env = build_settings(["apps: mnesia", "hex: 1", "nifs : vix-svg"])
        self.assertEqual(env["OTP_APPS"], "mnesia")
        self.assertEqual(env["HEX"], "1")
        self.assertEqual((env["EXTRA_NIFS"], env["VIX_PARTS"]), ("vix", "svg"))

    def test_the_nif_files_of_tailwind(self):
        # tailwind is a NIF of NIF files (scripts/file_nifs.sh): FILE_NIFS,
        # not EXTRA_NIFS, which links.
        env = build_settings(["nifs : tailwind,vix"])
        self.assertEqual((env["EXTRA_NIFS"], env["FILE_NIFS"]), ("vix", "tailwind"))
        env = build_settings(["nifs+: tailwind"])
        self.assertEqual((env["EXTRA_NIFS"], env["FILE_NIFS"]), ("", "tailwind"))
        # A build with no NIF files has no FILE_NIFS, so its KEY stays.
        self.assertNotIn("FILE_NIFS", build_settings(["nifs : vix"]))
        # Without Elixir, the build ignores the NIFs of a query, as for the
        # other NIFs.
        env = build_settings(["elixir_version: ", "nifs : tailwind"])
        self.assertNotIn("FILE_NIFS", env)
        # An issue (settings() with the choices) refuses it with no Elixir.
        choices = cb.dispatch(dict(inputs(["nifs : tailwind"]), INPUT_URL=""))
        with self.assertRaisesRegex(SystemExit, "need Elixir"):
            cb.settings(dict(choices, elixir=False, nifs=["tailwind"]))

    def test_a_url_of_tailwind(self):
        self.assertEqual(cb.url_inputs("plus.tailwind")["INPUT_NIFS"], "tailwind")
        self.assertEqual(cb.url_inputs("plus.rusty_csv.tailwind")["INPUT_NIFS"],
                         "rusty_csv tailwind")
        self.assertEqual(cb.url_inputs("only.tailwind")["INPUT_NIFS"], "default tailwind")
        with self.assertRaisesRegex(SystemExit, "Not NIFs that a build can use"):
            cb.url_inputs("plus.tailwind2")
        env = cb.settings(cb.dispatch({"INPUT_URL": "plus.tailwind"}))
        self.assertEqual(env["FILE_NIFS"], "tailwind")

    def test_bad_fields(self):
        cases = [
            (["email: jo@example.com"], "Not a field"),
            (["form: "], "Not a field"),
            (["hex: 1", "hex: 0"], "more than one time"),
            (["hex: ;"], "Not a value"),
            (["omit: kernel"], "leave out"),
            (["otp: keep", "omit: ssh"], "no field apps-="),
            (["k_ssl: ssh", "otp: keep"], "Not a value of the field k_ssl"),
            (["dnif1: exqlite"], "need dnifs=default"),
        ]
        for lines, message in cases:
            with self.subTest(lines=lines), self.assertRaisesRegex(SystemExit, message):
                inputs(lines)

    def test_a_bad_choice_fails_in_settings(self):
        with self.assertRaisesRegex(SystemExit, "Not a version of OTP"):
            build_settings(["otp_version: 28.0"])
        with self.assertRaisesRegex(SystemExit, "Not names of applications"):
            build_settings(["apps: 9bad"])


class SyntaxTools(unittest.TestCase):
    """syntax_tools is a default application (x509 and parse_trans need it
    when they compile, and edoc needs it)."""

    def test_a_default_build_keeps_it(self):
        env = build_settings(["hex: 0"])
        self.assertEqual(env["OTP_OMIT"], "")
        self.assertEqual(env["OTP_APPS"], "")
        env = build_settings(["apps: edoc"])
        self.assertEqual((env["OTP_APPS"], env["OTP_OMIT"]), ("edoc", ""))

    def test_a_build_can_leave_it_out(self):
        self.assertEqual(build_settings(["omit: syntax_tools"])["OTP_OMIT"], "syntax_tools")

    def test_edoc_needs_it(self):
        with self.assertRaisesRegex(SystemExit, "edoc needs syntax_tools. Keep syntax_tools"):
            build_settings(["apps: edoc", "omit: syntax_tools"])

    def test_a_form_of_before_leaves_it_out(self):
        # A confirm link of before this change has no box k_syntax_tools,
        # and its input keep names the default applications of then.
        old = ["keep"] + [a for a in cb.OMITTABLE if a != "syntax_tools"]
        self.assertEqual(cb.omitted(" ".join(old)), ["syntax_tools"])


class PlusMinus(unittest.TestCase):
    """NAME+= adds to the defaults and NAME-= takes from them. In a query,
    "+" is a space, so apps+= is the field "apps "."""

    def test_apps_minus_leaves_out_default_applications(self):
        env = inputs(["apps-: ssh,xmerl"])
        self.assertEqual(env["INPUT_KEEP"].split(),
                         ["keep"] + [a for a in cb.OMITTABLE if a not in ("ssh", "xmerl")])
        self.assertEqual(build_settings(["apps-: ssh,xmerl"])["OTP_OMIT"], "ssh xmerl")
        # omit is the older name, and gives the same inputs.
        self.assertEqual(inputs(["omit: ssh,xmerl"])["INPUT_KEEP"], env["INPUT_KEEP"])
        with self.assertRaisesRegex(SystemExit, "Not default applications"):
            inputs(["apps-: kernel"])
        with self.assertRaisesRegex(SystemExit, "no field apps-="):
            inputs(["apps-: ssh", "k_ssh: ", "otp: keep"])

    def test_apps_plus_adds_applications(self):
        for name in ("apps ", "apps+", "apps"):
            self.assertEqual(inputs([f"{name}: mnesia,eldap"])["INPUT_APPS"], "mnesia eldap")
        env = build_settings(["apps : mnesia", "apps-: ssh"])
        self.assertEqual((env["OTP_APPS"], env["OTP_OMIT"]), ("mnesia", "ssh"))

    def test_nifs_minus_leaves_out_default_nifs(self):
        env = inputs(["nifs-: bcrypt_elixir,argon2_elixir"])
        self.assertEqual(env["INPUT_NIFS"], "default exqlite")
        self.assertEqual(build_settings(["nifs-: bcrypt_elixir,argon2_elixir"])["NIFS_OMIT"],
                         "bcrypt_elixir argon2_elixir")
        env = inputs(["nifs : vix", "nifs-: exqlite"])
        self.assertEqual(env["INPUT_NIFS"], "default bcrypt_elixir argon2_elixir vix")
        with self.assertRaisesRegex(SystemExit, "Not default NIFs: vix"):
            inputs(["nifs-: vix"])
        with self.assertRaisesRegex(SystemExit, "not both"):
            inputs(["nifs: vix", "nifs-: exqlite"])
        with self.assertRaisesRegex(SystemExit, "no field nifs-="):
            inputs(["dnifs: default", "nifs-: exqlite"])

    def test_the_envelopes_take_the_new_fields(self):
        # The regex of the fields of a query in the envelopes of the FIFO
        # has the names of QUERY_SHORT.
        root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..")
        seeds = os.path.join(root, "priv", "seeds", "beam.com")
        for name in ("27-query-build.eml", "28-query.eml", "30-query-bad.eml",
                     "32-query-refused.eml", "33-query-not-yet.eml", "34-query-page.eml"):
            with open(os.path.join(seeds, name)) as f:
                text = f.read()
            self.assertIn("apps ?|apps[+-]|omit|", text, name)
            self.assertIn("|nifs ?|nifs[+-]|", text, name)


class CodeFlags(unittest.TestCase):
    """The debug information and the docs of OTP in the zip (DEBUG_INFO and
    OTP_DOCS of scripts/steps.sh)."""

    def test_a_query_with_the_flags(self):
        env = build_settings(["debug_info: 1", "otp_docs: 1"])
        self.assertEqual((env["DEBUG_INFO"], env["OTP_DOCS"]), ("1", "1"))
        env = build_settings(["otp_docs: 1"])
        self.assertEqual(env["OTP_DOCS"], "1")
        self.assertNotIn("DEBUG_INFO", env)

    def test_a_build_without_them_keeps_its_key(self):
        # As VIX_PARTS: only a chosen flag goes into the settings, so the
        # KEY of the builds of before stays the same.
        for lines in (["hex: 1"], ["debug_info: 0", "otp_docs: 0"]):
            env = build_settings(lines)
            self.assertNotIn("DEBUG_INFO", env)
            self.assertNotIn("OTP_DOCS", env)

    def test_an_empty_input_is_0(self):
        # 4-start.github.eml of a confirm link of before the flags sends
        # them empty.
        env = dict(cb.URL_DEFAULTS, INPUT_URL="", INPUT_DEBUG_INFO="", INPUT_OTP_DOCS="")
        choices = cb.dispatch(env)
        self.assertEqual((choices["debug_info"], choices["otp_docs"]), (False, False))
        with self.assertRaisesRegex(SystemExit, "must be 0 or 1"):
            cb.dispatch(dict(env, INPUT_DEBUG_INFO="2"))
        with self.assertRaisesRegex(SystemExit, "Not a value"):
            inputs(["otp_docs: ;"])

    def test_an_issue_with_the_check_boxes(self):
        body = ("### Debug information and docs\n\n"
                "- [x] Debug information of OTP and Elixir (the chunk Dbgi)\n"
                "- [ ] Docs of OTP (the chunk Docs)\n")
        choices = cb.issue(body)
        self.assertEqual((choices["debug_info"], choices["otp_docs"]), (True, False))
        self.assertEqual(cb.settings(choices)["DEBUG_INFO"], "1")
        self.assertEqual(cb.issue("")["debug_info"], False)



class OpenSSLVersions(unittest.TestCase):
    """The choice of the version of OpenSSL (OPENSSL_VERSIONS)."""

    def test_the_default_is_in_the_table(self):
        default = cb.defaults()
        self.assertEqual(cb.OPENSSL_VERSIONS[default["OPENSSL_VERSION"]], default["OPENSSL_COMMIT"])
        self.assertIn("3.5.10", cb.OPENSSL_VERSIONS)

    def test_a_query_with_another_version(self):
        env = inputs(["openssl_version: 3.5.10"])
        self.assertEqual(env["INPUT_OPENSSL_VERSION"], "3.5.10")
        settings = build_settings(["openssl_version: 3.5.10"])
        self.assertEqual((settings["OPENSSL_VERSION"], settings["OPENSSL_COMMIT"]),
                         ("3.5.10", cb.OPENSSL_VERSIONS["3.5.10"]))

    def test_the_default_keeps_the_key(self):
        # As VIX_PARTS: the default version is not in the settings, so the
        # KEY of the builds of before stays the same.
        default = cb.defaults()["OPENSSL_VERSION"]
        for lines in (["hex: 1"], [f"openssl_version: {default}"]):
            self.assertNotIn("OPENSSL_VERSION", build_settings(lines))
        a = cb.key(build_settings(["hex: 1"]), "s")
        b = cb.key(build_settings(["hex: 1", "openssl_version: 3.5.10"]), "s")
        self.assertNotEqual(a, b)

    def test_an_unknown_version_is_refused(self):
        with self.assertRaisesRegex(SystemExit, "Not a version of OpenSSL"):
            build_settings(["openssl_version: 3.0.1"])
        with self.assertRaisesRegex(SystemExit, "Not a value"):
            inputs(["openssl_version: 3.5;"])

    def test_an_empty_input_is_the_default(self):
        # A confirm link of before the choice sends no openssl_version.
        env = dict(cb.URL_DEFAULTS, INPUT_URL="")
        env.pop("INPUT_OPENSSL_VERSION")
        self.assertNotIn("OPENSSL_VERSION", cb.settings(cb.dispatch(env)))

    def test_an_issue_with_the_dropdown(self):
        body = "### OpenSSL version\n\n3.5.10 (long-term support, until April 2030)\n"
        self.assertEqual(cb.settings(cb.issue(body))["OPENSSL_VERSION"], "3.5.10")
        self.assertNotIn("OPENSSL_VERSION", cb.settings(cb.issue("")))

    def test_the_forms_and_the_envelopes_have_each_version(self):
        root = os.path.join(HERE, "..")

        def read(*path):
            with open(os.path.join(root, *path)) as f:
                return f.read()
        page = read("priv", "seeds", "beam.com", "1-page.answer.eml")
        template = read(".github", "ISSUE_TEMPLATE", "custom_build.yml")
        default = cb.defaults()["OPENSSL_VERSION"]
        for v in cb.OPENSSL_VERSIONS:
            selected = " selected" if v == default else ""
            self.assertIn(f'<option value="{v}"{selected}>{v}', page)
            self.assertIn(f"        - {v} (", template)
        self.assertIn(f"        - {default} (default)", template)
        for name in ("2-request.eml", "3-confirm.eml", "4-start.eml"):
            self.assertIn("\nopenssl_version: ^(?<openssl_version>|", read("priv", "seeds", "beam.com", name), name)
        self.assertIn("&openssl_version=$openssl_version&", read("priv", "seeds", "beam.com", "2-request.email.eml"))
        self.assertIn('name="openssl_version" value="$openssl_version"', read("priv", "seeds", "beam.com", "3-confirm.answer.eml"))
        self.assertIn('"openssl_version": "$openssl_version"', read("priv", "seeds", "beam.com", "4-start.github.eml"))
        for name in ("27-query-build.eml", "28-query.eml", "30-query-bad.eml",
                     "32-query-refused.eml", "33-query-not-yet.eml", "34-query-page.eml"):
            self.assertIn("|openssl_version|", read("priv", "seeds", "beam.com", name), name)
        workflow = read(".github", "workflows", "custom-build.yml")
        self.assertIn("INPUT_OPENSSL_VERSION: ${{ inputs.openssl_version }}", workflow)
        self.assertNotIn("\n  OPENSSL_VERSION:", workflow.split("\njobs:\n", 1)[0])

    def test_the_versions_workflow_has_each_version(self):
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            cb.main(["custom_build.py", "versions"])
        data = cb.json.loads(out.getvalue())
        others = [p["openssl"] for p in data["pairs"] if p["openssl"] != data["default_openssl"]]
        self.assertEqual(sorted(others), sorted(v for v in cb.OPENSSL_VERSIONS if v != data["default_openssl"]))
        self.assertTrue(all("openssl_commit" in p for p in data["pairs"]))


class OtpElixirVersions(unittest.TestCase):
    """The choice of the versions of Erlang/OTP and Elixir (OTP_VERSIONS and
    ELIXIR_VERSIONS)."""

    def read(self, *path):
        with open(os.path.join(HERE, "..", *path)) as f:
            return f.read()

    def rule(self, name):
        # The rule of a field of the ingress envelope 2-request.eml, as a
        # Python regular expression.
        line = [l for l in self.read("priv", "seeds", "beam.com", "2-request.eml").splitlines()
                if l.startswith(name + ": ")][0]
        return re.compile(line.split(": ", 1)[1].replace("(?<", "(?P<"))

    def test_the_newest_versions_are_in_the_tables(self):
        self.assertIn("29.2", cb.OTP_VERSIONS)
        self.assertIn("29.1.3", cb.OTP_VERSIONS)
        self.assertIn("1.21.0-rc.0", cb.ELIXIR_VERSIONS)

    def test_a_query_and_an_issue_with_the_newest_versions(self):
        settings = build_settings(["otp_version: 29.2", "elixir_version: 1.21.0-rc.0"])
        self.assertEqual((settings["OTP_VERSION"], settings["OTP_COMMIT"]),
                         ("29.2", cb.OTP_VERSIONS["29.2"]))
        self.assertEqual((settings["ELIXIR_VERSION"], settings["ELIXIR_COMMIT"]),
                         ("1.21.0-rc.0", cb.ELIXIR_VERSIONS["1.21.0-rc.0"]))
        body = ("### Erlang/OTP version\n\n29.1.3\n\n"
                "### Elixir version\n\n1.21.0-rc.0 (release candidate)\n")
        settings = cb.settings(cb.issue(body))
        self.assertEqual((settings["OTP_VERSION"], settings["ELIXIR_VERSION"]), ("29.1.3", "1.21.0-rc.0"))

    def test_the_livebook_build_finds_the_commit_of_each_version(self):
        # The site uses the beam.com of edge, which can have an earlier
        # version than the sources. A curl that only prints its URL shows
        # the commit that wasm/livebook/setup.sh takes.
        for version, commit in cb.OTP_VERSIONS.items():
            with self.subTest(version), tempfile.TemporaryDirectory() as tmp:
                for name, text in (("beam.com", f"echo '  Erlang/OTP  : {version}'"),
                                   ("curl", "echo \"$@\"; exit 1")):
                    with open(os.path.join(tmp, name), "w") as f:
                        f.write(f"#!/bin/sh\n{text}\n")
                    os.chmod(f.name, 0o755)
                env = {k: v for k, v in os.environ.items() if k != "OTP_COMMIT"}
                env.update(BEAM_COM=os.path.join(tmp, "beam.com"),
                           PATH=tmp + os.pathsep + os.environ["PATH"])
                run = subprocess.run(["sh", os.path.join(HERE, "..", "wasm", "livebook", "setup.sh"),
                                      os.path.join(tmp, "build")],
                                     env=env, capture_output=True, text=True)
                self.assertIn(f"/erlang/otp/{commit}/lib/os_mon/", run.stdout, run.stderr)

    def test_another_release_candidate_is_refused(self):
        with self.assertRaisesRegex(SystemExit, "Not a version of Elixir"):
            build_settings(["elixir_version: 1.21.0-rc.9"])

    def test_the_rules_of_the_envelopes_take_each_version(self):
        otp, elixir = self.rule("otp_version"), self.rule("elixir_version")
        for v in cb.OTP_VERSIONS:
            self.assertTrue(otp.fullmatch(v), v)
        for v in cb.ELIXIR_VERSIONS:
            self.assertTrue(elixir.fullmatch(v), v)
        for v in ("1.21.0-rc", "1.21.0-beta.1", "1.21.0-rc.0;", "1.21.0-rc.100"):
            self.assertFalse(elixir.fullmatch(v), v)
        rules = [l for l in self.read("priv", "seeds", "beam.com", "2-request.eml").splitlines()
                 if l.startswith("elixir_version: ")]
        for name in ("3-confirm.eml", "4-start.eml"):
            self.assertIn(rules[0], self.read("priv", "seeds", "beam.com", name), name)

    def test_the_forms_have_each_version(self):
        page = self.read("priv", "seeds", "beam.com", "1-page.answer.eml")
        template = self.read(".github", "ISSUE_TEMPLATE", "custom_build.yml")
        default = cb.defaults()
        for table, name in ((cb.OTP_VERSIONS, "OTP_VERSION"), (cb.ELIXIR_VERSIONS, "ELIXIR_VERSION")):
            for v in table:
                selected = " selected" if v == default[name] else ""
                self.assertIn(f'<option value="{v}"{selected}>{v}', page)
                self.assertIn(f"        - {v}", template)
            self.assertIn(f"        - {default[name]} (default)", template)

    def test_a_patch_until_a_version(self):
        # patch_applies of scripts/steps.sh: a line "Until: 1.20" in the
        # text of a patch.
        root = os.path.join(HERE, "..")

        def applies(patch, version):
            return subprocess.run(["sh", os.path.join(root, "scripts", "steps.sh"), "applies",
                                   os.path.join(root, patch), version]).returncode == 0
        lock = os.path.join("patches", "elixir", "0001-mix-lock-port-file.patch")
        self.assertTrue(applies(lock, "1.20.5"))
        self.assertTrue(applies(lock, "1.20.4"))
        self.assertFalse(applies(lock, "1.21.0-rc.0"))
        self.assertFalse(applies(lock, "2.0.0"))
        for v in cb.OTP_VERSIONS:
            self.assertTrue(applies(os.path.join("patches", "otp", "0001-cosmopolitan.patch"), v))


class FormNames(unittest.TestCase):
    def test_a_get_of_the_form_gives_the_inputs_of_the_email_path(self):
        # The fields of 1-page.answer.eml, as a browser sends them, and the
        # inputs that 4-start.github.eml would send for them.
        lines = ["apps: ", "a_mnesia: mnesia", "a_os_mon: ", "dnifs: default",
                 "dnif1: exqlite", "dnif2: ", "dnif3: argon2_elixir", "elixir_version: 1.20.4",
                 "hex: 0", "jit: 1", "k_asn1: asn1", "k_ssl: ", "k_public_key: public_key",
                 "nif2: vix", "nif5: vix-icc", "nif9: tailwind", "otp: keep", "otp_version: 29.1.1",
                 "rebar3: 0", "sqlite: 1", "wasm: 1", "debug_info: 0", "otp_docs: 1"]
        env = inputs(sorted(lines))
        self.assertEqual(env["INPUT_APPS"], "mnesia")
        self.assertEqual(env["INPUT_KEEP"], "keep asn1 public_key")
        self.assertEqual(env["INPUT_NIFS"], "default exqlite argon2_elixir vix vix-icc tailwind")
        self.assertEqual((env["INPUT_ELIXIR"], env["INPUT_ELIXIR_VERSION"]), ("", "1.20.4"))
        settings = build_settings(sorted(lines))
        self.assertEqual(settings["NIFS_OMIT"], "bcrypt_elixir")
        self.assertEqual((settings["EXTRA_NIFS"], settings["FILE_NIFS"]), ("vix", "tailwind"))
        self.assertEqual(settings["OTP_DOCS"], "1")
        self.assertNotIn("DEBUG_INFO", settings)
        self.assertEqual(settings["OTP_OMIT"],
                         " ".join(a for a in sorted(cb.OMITTABLE) if a not in ("asn1", "public_key")))


class Release(unittest.TestCase):
    def setUp(self):
        self.saved = (cb.upload, cb.asset_name, cb.assets, cb.keep, os.environ.get("URL"),
                      os.environ.get("GITHUB_OUTPUT"))
        self.uploads = []
        self.kept = []
        cb.upload = lambda name, data, kind: self.uploads.append((name, data, kind))
        cb.keep = lambda data, digest: self.kept.append((data, digest)) or "https://kept/x"
        cb.asset_name = lambda: "beam-0123456789abcdef.com"
        os.environ.pop("URL", None)

    def tearDown(self):
        cb.upload, cb.asset_name, cb.assets, cb.keep, url, output = self.saved
        if url is not None:
            os.environ["URL"] = url
        if output is None:
            os.environ.pop("GITHUB_OUTPUT", None)
        else:
            os.environ["GITHUB_OUTPUT"] = output

    def test_put_keeps_the_file_then_gives_the_sha256_first_and_the_outputs(self):
        name = "beam-0123456789abcdef.com"
        with tempfile.TemporaryDirectory() as tmp:
            file, output = os.path.join(tmp, "beam.com"), os.path.join(tmp, "out")
            with open(file, "wb") as f:
                f.write(b"the file")
            os.environ["GITHUB_OUTPUT"] = output
            cb.put(file)
            digest = hashlib.sha256(b"the file").hexdigest()
            self.assertEqual(self.kept, [(b"the file", digest)])
            self.assertEqual(self.uploads[:2], [
                (f"{name}.sha256", f"{digest}  {name}\n".encode(), "text/plain"),
                (name, b"the file", "application/octet-stream"),
            ])
            self.assertEqual(self.uploads[2][0::2], (f"{name}.json", "application/json"))
            info = cb.json.loads(self.uploads[2][1])
            self.assertEqual((info["sha256"], info["kept"]), (digest, "https://kept/x"))
            with open(output) as f:
                self.assertEqual(f.read(), f"name={name}\nsha256={digest}\n")
            # The line of the .sha256 file passes sha256sum -c.
            check = subprocess.run(["sha256sum", "-c", "-"], cwd=tmp, capture_output=True,
                                   input=self.uploads[0][1].replace(name.encode(), b"beam.com"))
            self.assertEqual(check.returncode, 0)

    def test_put_with_no_github_output(self):
        os.environ.pop("GITHUB_OUTPUT", None)
        with tempfile.NamedTemporaryFile() as f:
            cb.put(f.name)
        self.assertEqual([u[0] for u in self.uploads], [
            "beam-0123456789abcdef.com.sha256", "beam-0123456789abcdef.com",
            "beam-0123456789abcdef.com.json"])

    def test_today_does_not_count_a_sha256_file(self):
        now = datetime.datetime(2026, 11, 6, 12, tzinfo=datetime.timezone.utc)
        cb.assets = lambda: [dict(a, browser_download_url="https://x/" + a["name"]) for a in [
            {"name": "beam-u.q.0123.com", "created_at": "2026-11-06T01:00:00Z"},
            {"name": "beam-u.q.0123.com.sha256", "created_at": "2026-11-06T01:00:00Z"},
            {"name": "beam-u.q.0123.com.json", "created_at": "2026-11-06T01:00:00Z"},
            {"name": "beam-u.q.0123.com.new", "created_at": "2026-11-06T01:00:00Z"},
            {"name": "beam-u.q.4567.20261106.txt", "created_at": "2026-11-06T02:00:00Z"},
            {"name": "beam-u.q.89ab.com", "created_at": "2026-11-05T23:00:00Z"},
        ]]
        self.assertEqual(cb.today(now, read=lambda url: b"{}"), 2)

    def test_built_today_counts_people_and_rebuilds_apart(self):
        now = datetime.datetime(2026, 11, 6, 12, tzinfo=datetime.timezone.utc)
        day = "2026-11-06T01:00:00Z"
        cb.assets = lambda: [
            {"name": n, "created_at": day, "browser_download_url": f"https://x/{n}"}
            for n in ("beam-u.q.0123.com", "beam-u.q.0123.com.json",
                      "beam-u.q.4567.com", "beam-u.q.4567.com.json",
                      "beam-0123456789abcdef.com")]
        jsons = {"https://x/beam-u.q.0123.com.json": b'{"rebuild": true}',
                 "https://x/beam-u.q.4567.com.json": b'{"rebuild": false}'}
        self.assertEqual(cb.built_today(now, read=lambda url: jsons[url]), (2, 1))


def asset(name, number, created="2026-11-06T01:00:00Z"):
    return {"name": name, "id": number, "created_at": created,
            "browser_download_url": f"https://example.invalid/{name}"}


class Saved(unittest.TestCase):
    """Keeps the functions and the variables that a test changes."""
    NAMES = ("upload", "replace", "asset_name", "assets", "release", "github", "facts",
             "today", "built_today", "source", "url_key", "stale_urls", "keep")
    VARIABLES = ("GITHUB_OUTPUT", "GITHUB_REPOSITORY", "GITHUB_SHA", "URL", "KEY",
                 "INPUT_QUERY", "GITHUB_SERVER_URL", "INPUT_REBUILD", "GITHUB_RUN_NUMBER")

    def setUp(self):
        self.saved = {n: getattr(cb, n) for n in self.NAMES}
        self.variables = {n: os.environ.get(n) for n in self.VARIABLES}
        os.environ["GITHUB_REPOSITORY"] = "o/r"
        self.out = io.StringIO()
        self.enterContext(contextlib.redirect_stdout(self.out))
        self.calls = []
        cb.github = lambda path, method="GET", data=None, content_type=None, base=None: (
            self.calls.append((method, path, data)) or self.answer(method, path))

    def answer(self, method, path):
        return {"id": 99} if method == "POST" else None

    def tearDown(self):
        for n, f in self.saved.items():
            setattr(cb, n, f)
        for n, v in self.variables.items():
            if v is None:
                os.environ.pop(n, None)
            else:
                os.environ[n] = v


class Source(unittest.TestCase):
    def git(self, *args):
        trees = {
            "": "040000 tree aa\tscripts\n040000 tree bb\tdocs\n100644 blob cc\tREADME.md\n"
                "100644 blob dd\tMakefile\n",
            "scripts/": "100644 blob ee\tscripts/steps.sh\n100644 blob ff\tscripts/custom_build.py\n",
        }
        return trees[args[-1] if args[-1] != "commit" else ""]

    def test_custom_build_py_is_not_in_the_source(self):
        self.assertEqual(cb.source("commit", self.git), "ee scripts/steps.sh\ndd Makefile\n")

    def test_no_scripts_is_no_source(self):
        with self.assertRaises(SystemExit):
            cb.source("commit", lambda *args: "100644 blob dd\tMakefile\n")

    def test_the_workflow_of_the_caches_follows_the_tested_builds(self):
        """custom-build-caches.yml starts after a build of main ("Build and
        test BEAM.com"), not on a push, and builds the commit of the tag
        edge: the ref of the rebuilds and of the FIFO."""
        workflows = os.path.join(HERE, "..", ".github", "workflows")
        with open(os.path.join(workflows, "custom-build-caches.yml")) as f:
            text = f.read()
        with open(os.path.join(workflows, "build.yml")) as f:
            name = f.readline().strip()
        self.assertEqual(name, "name: Build and test BEAM.com")
        on = text.split("\non:\n", 1)[1].split("\npermissions:", 1)[0]
        self.assertIn('    workflows: ["Build and test BEAM.com"]\n', on)
        self.assertIn("    branches: [main]\n", on)
        self.assertNotIn("push:", on)
        self.assertIn(f"git/ref/tags/{cb.TESTED_REF}", text)
        self.assertEqual(cb.TESTED_REF, "edge")
        with open(os.path.join(HERE, "..", "scripts", "beam-fifo.py")) as f:
            self.assertIn(f'"GITHUB_REF": "{cb.TESTED_REF}"', f.read())

    def test_the_parts_take_the_versions_of_the_commit_of_the_build(self):
        """custom-build-parts.yml reads the versions of cosmocc, OpenSSL and
        emsdk from the scripts/steps.sh of the commit that it builds, not
        from its own env: custom-build-caches.yml runs the file of main for
        the commit of edge, and the SHA-256 of cosmocc comes from that
        commit."""
        workflows = os.path.join(HERE, "..", ".github", "workflows")
        with open(os.path.join(workflows, "custom-build-parts.yml")) as f:
            text = f.read()
        with open(os.path.join(HERE, "..", "scripts", "steps.sh")) as f:
            steps = f.read()
        head = text.split("\njobs:\n", 1)[0]
        names = ("COSMOCC_VERSION", "OPENSSL_VERSION", "EMSDK_VERSION")
        for name in names:
            self.assertNotIn(f"  {name}:", head)
            self.assertRegex(steps, rf"(?m)^{name}=\${{{name}:-[^}}]+}}$")
        self.assertIn(f"for v in {' '.join(names)}; do", text)
        self.assertLess(text.index("- name: The versions of the commit"),
                        text.index("env.COSMOCC_VERSION"))


class Put(Saved):
    def test_a_url_replaces_its_files_and_puts_its_facts_last(self):
        stored = []
        cb.replace = lambda name, data, kind: stored.append((name, data, kind))
        cb.keep = lambda data, digest: "https://kept/x"
        cb.upload = lambda *args: self.fail("upload for a URL")
        cb.asset_name = lambda: "beam-u.q.0123.com"
        os.environ.update(URL="q.0123", KEY="k" * 64, GITHUB_SHA="c" * 40, INPUT_QUERY="jit: 0&")
        os.environ.pop("GITHUB_OUTPUT", None)
        os.environ.pop("INPUT_REBUILD", None)
        with tempfile.NamedTemporaryFile() as f:
            cb.put(f.name)
        self.assertEqual([s[0] for s in stored], [
            "beam-u.q.0123.com.sha256", "beam-u.q.0123.com", "beam-u.q.0123.com.json"])
        self.assertEqual(stored[2][2], "application/json")
        self.assertEqual(cb.json.loads(stored[2][1]),
                         {"key": "k" * 64, "commit": "c" * 40, "query": "jit: 0&", "kept": "https://kept/x",
                          "sha256": hashlib.sha256(b"").hexdigest(), "rebuild": False})
        # A run with the input rebuild marks its file as a new build of the URL.
        stored.clear()
        os.environ["INPUT_REBUILD"] = "1"
        with tempfile.NamedTemporaryFile() as f:
            cb.put(f.name)
        self.assertIs(cb.json.loads(stored[2][1])["rebuild"], True)


class Queue(Saved):
    def setUp(self):
        super().setUp()
        os.environ["GITHUB_RUN_NUMBER"] = "7"

    def answer(self, method, path):
        return {"workflow_runs": []}

    def test_people_have_their_limit(self):
        os.environ.pop("INPUT_REBUILD", None)
        cb.built_today = lambda: (cb.DAILY - 1, cb.REBUILD_DAILY)
        self.assertIsNone(cb.queue(sleep=lambda s: None))
        cb.built_today = lambda: (cb.DAILY, 0)
        self.assertEqual(cb.queue(sleep=lambda s: None), "daily_limit")

    def test_the_rebuilds_have_their_limit(self):
        os.environ["INPUT_REBUILD"] = "1"
        cb.built_today = lambda: (cb.DAILY, cb.REBUILD_DAILY - 1)
        self.assertIsNone(cb.queue(sleep=lambda s: None))
        cb.built_today = lambda: (0, cb.REBUILD_DAILY)
        self.assertEqual(cb.queue(sleep=lambda s: None), "daily_limit")


class Replace(Saved):
    def release_with(self, *names):
        cb.release = lambda create=False: {
            "assets": [asset(n, i) for i, n in enumerate(names, 1)],
            "upload_url": "https://uploads.invalid/assets{?name,label}"}

    def test_the_new_file_goes_in_before_the_delete_of_the_old_one(self):
        self.release_with("a.com")
        cb.replace("a.com", b"new", "text/plain")
        self.assertEqual(self.calls, [
            ("POST", "?name=a.com.new", b"new"),
            ("DELETE", "/repos/o/r/releases/assets/1", None),
            ("PATCH", "/repos/o/r/releases/assets/99", b'{"name": "a.com"}'),
        ])

    def test_an_old_new_file_goes_first(self):
        self.release_with("a.com", "a.com.new")
        cb.replace("a.com", b"new", "text/plain")
        self.assertEqual(self.calls[0], ("DELETE", "/repos/o/r/releases/assets/2", None))
        self.assertEqual(len(self.calls), 4)

    def test_no_old_file_is_an_upload(self):
        self.release_with("b.com")
        uploads = []
        cb.upload = lambda *args: uploads.append(args)
        cb.replace("a.com", b"new", "text/plain")
        self.assertEqual((uploads, self.calls), ([("a.com", b"new", "text/plain")], []))


class Facts(Saved):
    def test_the_facts_of_a_file(self):
        read = lambda data: (lambda url: data)
        self.assertEqual(cb.facts(None), {})
        self.assertEqual(cb.facts(asset("a.json", 1), read(b'{"key": "k"}')), {"key": "k"})
        self.assertEqual(cb.facts(asset("a.json", 1), read(b"[1]")), {})
        self.assertEqual(cb.facts(asset("a.json", 1), read(b"{no")), {})
        self.assertEqual(cb.facts(asset("a.json", 1), read(b" " * 65537)), {})

    def test_current(self):
        cb.asset_name = lambda: "beam-u.q.0123.com"
        os.environ["KEY"] = "k1"
        cb.facts = lambda a: {"key": "k1"} if a else {}
        cb.assets = lambda: []
        self.assertFalse(cb.current())
        cb.assets = lambda: [asset("beam-u.q.0123.com", 1)]
        self.assertFalse(cb.current())
        cb.assets = lambda: [asset("beam-u.q.0123.com", 1), asset("beam-u.q.0123.com.json", 2)]
        self.assertTrue(cb.current())
        os.environ["KEY"] = "k2"
        self.assertFalse(cb.current())


Q0, Q4 = "0" * 32, "4" * 32


class Urls(Saved):
    FILES = ["beam-u.plus.vix.com", "beam-u.plus.vix.com.json", f"beam-u.q.{Q0}.com",
             f"beam-u.q.{Q4}.com", f"beam-u.q.{Q4}.com.json", "beam-u.only.zzz.com",
             "beam-u.plus.vix.20261106.txt", "beam-0123456789abcdef.com", "beam-u.only.zzz.com.new"]
    FACTS = {"beam-u.plus.vix.com.json": {"key": "old"},
             f"beam-u.q.{Q4}.com.json": {"key": f"new-q.{Q4}", "query": "jit: 0&"}}

    def setUp(self):
        super().setUp()
        cb.facts = lambda a, read=None: self.FACTS.get(a["name"], {}) if a else {}

        def url_key(url, query, text):
            if url == "only.zzz":
                cb.fail("Not NIFs that a build can use: zzz")
            return f"new-{url}"
        cb.url_key = url_key

    def test_the_stale_urls(self):
        found = [asset(n, i) for i, n in enumerate(self.FILES, 1)]
        self.assertEqual(cb.stale_urls(found, "text"), [("plus.vix", "")])
        self.assertEqual(self.out.getvalue(), (
            f"beam-u.only.zzz.com: no new build (Not NIFs that a build can use: zzz)\n"
            f"beam-u.q.{Q0}.com: no query in beam-u.q.{Q0}.com.json, so no new build\n"))

    def test_the_oldest_file_first(self):
        # The name sorts last, and the file is the oldest: its new build
        # comes first, so a limit of each day does not leave it out.
        q = "f" * 32
        self.FACTS = dict(self.FACTS, **{
            f"beam-u.q.{Q4}.com.json": {"key": "x", "query": "jit: 0&"},
            f"beam-u.q.{q}.com.json": {"key": "x", "query": "jit: 1&"}})
        found = [asset(f"beam-u.q.{Q4}.com", 1, "2026-11-29T13:00:00Z"),
                 asset(f"beam-u.q.{Q4}.com.json", 2, "2026-11-29T13:00:00Z"),
                 asset(f"beam-u.q.{q}.com", 3, "2026-11-18T05:00:00Z"),
                 asset(f"beam-u.q.{q}.com.json", 4, "2026-11-18T05:00:00Z")]
        self.assertEqual(cb.stale_urls(found, "text"),
                         [(f"q.{q}", "jit: 1&"), (f"q.{Q4}", "jit: 0&")])

    def test_a_stale_query(self):
        self.FACTS = dict(self.FACTS, **{f"beam-u.q.{Q4}.com.json": {"key": "x", "query": "jit: 0&"}})
        found = [asset(f"beam-u.q.{Q4}.com", 1), asset(f"beam-u.q.{Q4}.com.json", 2)]
        self.assertEqual(cb.stale_urls(found, "text"), [(f"q.{Q4}", "jit: 0&")])

    def test_the_key_of_a_url(self):
        lines = ["jit: 0"]
        u, q = url(lines)
        env = cb.settings(cb.dispatch({"INPUT_URL": u, "INPUT_QUERY": q}))
        self.assertEqual(self.saved["url_key"](u, q, "text"), cb.key(env, "text"))

    def test_delete_marks(self):
        cb.assets = lambda: [asset(n, i) for i, n in enumerate(self.FILES, 1)]
        cb.delete_marks()
        self.assertEqual(self.calls, [("DELETE", "/repos/o/r/releases/assets/7", None)])

    def test_run_of(self):
        runs = [
            {"display_title": "Rebuild of the URL plus.vix", "created_at": "2026-11-06T01:00:00Z",
             "run_number": 5},
            {"display_title": "Rebuild of the URL plus.vix", "created_at": "2026-11-06T03:00:00Z",
             "run_number": 8},
            {"display_title": "Rebuild of the URL plus.vix", "created_at": "2026-11-06T02:00:00Z",
             "run_number": 7},
            {"display_title": "Custom build of the URL plus.vix",
             "created_at": "2026-11-06T02:00:00Z", "run_number": 6},
        ]
        self.assertEqual(cb.run_of(runs, "Rebuild of the URL plus.vix", "2026-11-06T02:00:00Z")
                         ["run_number"], 7)
        self.assertIsNone(cb.run_of(runs, "Rebuild of the URL q.0", "2026-11-06T00:00:00Z"))


class Rebuild(Saved):
    NOW = datetime.datetime(2026, 11, 6, 12, tzinfo=datetime.timezone.utc)

    def setUp(self):
        super().setUp()
        cb.assets = lambda: []
        cb.source = lambda commit: "text"
        cb.stale_urls = lambda found, text: [("plus.vix", ""), ("q.0123", "jit: 0&")]
        cb.built_today = lambda: (0, 0)
        self.polls = []
        self.time = [0]

    def answer(self, method, path):
        if method != "GET":
            return None
        return {"workflow_runs": self.polls.pop(0) if self.polls else []}

    def rebuild(self):
        def sleep(seconds):
            self.time[0] += seconds
        cb.rebuild_urls("c" * 40, sleep=sleep, clock=lambda: self.time[0], now=lambda: self.NOW)

    def title(self, url, status, conclusion=None):
        return [{"display_title": f"Rebuild of the URL {url}", "created_at": "2026-11-06T12:00:05Z",
                 "run_number": 3, "status": status, "conclusion": conclusion,
                 "html_url": "https://example.invalid/run"}]

    def test_one_build_at_a_time(self):
        self.polls = [[], self.title("plus.vix", "in_progress"),
                      self.title("plus.vix", "completed", "success"),
                      self.title("q.0123", "completed", "success")]
        self.rebuild()
        dispatches = [cb.json.loads(c[2]) for c in self.calls if c[0] == "POST"]
        self.assertEqual(dispatches, [
            {"ref": "edge", "inputs": {"url": "plus.vix", "query": "", "rebuild": "1"}},
            {"ref": "edge", "inputs": {"url": "q.0123", "query": "jit: 0&", "rebuild": "1"}},
        ])
        self.assertEqual(self.polls, [])
        # The second dispatch comes after the end of the first run.
        methods = [c[0] for c in self.calls]
        self.assertEqual(methods, ["POST", "GET", "GET", "GET", "POST", "GET"])

    def test_the_limit_of_each_day(self):
        cb.built_today = lambda: (0, cb.REBUILD_DAILY)
        self.rebuild()
        self.assertEqual(self.calls, [])
        self.assertIn("the other URLs wait for the next run", self.out.getvalue())

    def test_the_builds_of_people_do_not_stop_the_rebuilds(self):
        cb.built_today = lambda: (cb.DAILY, 0)
        self.polls = [self.title("plus.vix", "completed", "success"),
                      self.title("q.0123", "completed", "success")]
        self.rebuild()
        self.assertEqual([c[0] for c in self.calls].count("POST"), 2)

    def test_a_run_that_does_not_show(self):
        self.rebuild()
        self.assertEqual([c[0] for c in self.calls].count("POST"), 2)
        self.assertGreater(self.time[0], 2 * cb.NEW_RUN_SECONDS)

    def test_a_run_that_does_not_end(self):
        self.polls = [self.title("plus.vix", "in_progress")] * 1000
        cb.stale_urls = lambda found, text: [("plus.vix", "")]
        self.rebuild()
        self.assertGreater(self.time[0], cb.REBUILD_SECONDS)
        self.assertLess(self.time[0], cb.REBUILD_SECONDS + 60)


class Keep(Saved):
    def test_keep_puts_the_bytes_in_the_release_of_the_month(self):
        uploads = []
        cb.upload = lambda name, data, kind, tag="": uploads.append((name, data, kind, tag))
        os.environ["GITHUB_SERVER_URL"] = "https://github.com"
        now = datetime.datetime(2026, 11, 8, 3, tzinfo=datetime.timezone.utc)
        url = cb.keep(b"x", "d" * 64, now)
        self.assertEqual(uploads, [(f"beam-{'d' * 64}.com", b"x", "application/octet-stream",
                                    "kept-202611")])
        self.assertEqual(url, f"https://github.com/o/r/releases/download/kept-202611/beam-{'d' * 64}.com")

    def test_a_new_release_of_kept_files(self):
        def answer(method, path):
            if method == "GET":
                raise cb.urllib.error.HTTPError(path, 404, "Not Found", {}, None)
            return {"assets": []}
        self.answer = answer
        cb.release(create=True, tag="kept-202611")
        method, path, data = self.calls[-1]
        body = cb.json.loads(data)
        self.assertEqual((method, path), ("POST", "/repos/o/r/releases"))
        self.assertEqual((body["tag_name"], body["name"], body["prerelease"], body["make_latest"]),
                         ("kept-202611", "Kept custom builds of 2026-11", True, "false"))
        self.assertIn("No job deletes these files", body["body"])

    def test_no_job_deletes_a_kept_file(self):
        """The cleanups read only the release RELEASE."""
        self.assertEqual(cb.release.__defaults__, (False, cb.RELEASE))
        for name in ("custom-build.yml", "custom-build-caches.yml"):
            with open(os.path.join(HERE, "..", ".github", "workflows", name)) as f:
                self.assertNotIn(cb.KEPT, f.read())


if __name__ == "__main__":
    unittest.main()
