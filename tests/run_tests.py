import os
import subprocess
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BINARY = os.path.join(ROOT, "bminor")


def run(arguments):
    return subprocess.run([BINARY] + arguments, cwd=ROOT, capture_output=True, text=True)


def write_source(source):
    handle, path = tempfile.mkstemp(suffix=".bminor", dir=ROOT)
    with os.fdopen(handle, "w", encoding="utf-8") as stream:
        stream.write(source)
    return os.path.basename(path)


def main():
    valid = write_source("""global_value: integer = 4;
add: function integer (left: integer, right: integer);
add: function integer (left: integer, right: integer) = {
    return left + right;
}
main: function integer () = {
    value: integer = add(global_value, 2);
    {
        value: integer = 9;
        print value;
    }
    return value;
}
""")
    invalid = write_source("""main: function integer () = {
    number: integer = "wrong";
    if (number) return true;
    missing = 1;
    return false;
}
""")
    incomplete = write_source("""add: function integer (left: integer, right: integer);
main: function integer () = {
    value: integer = 3;
    flag: boolean = true;
    add(3, );
    return 0;
}
""")
    try:
        result = run(["--check", valid])
        assert result.returncode == 0, result.stderr
        assert "shadows an outer declaration" in result.stderr

        result = run(["--check", invalid])
        assert result.returncode == 1
        assert "initializer has type string" in result.stderr
        assert "control-flow condition must be boolean" in result.stderr
        assert "undefined symbol 'missing'" in result.stderr

        result = run(["--complete=5:12", incomplete])
        assert result.returncode == 0
        assert "value\tvariable\tinteger" in result.stdout
        assert "flag" not in result.stdout
        assert result.stderr == ""

        result = run(["--hover=7:6", valid])
        assert result.returncode == 0
        assert "value\nvariable\ninteger" in result.stdout

        result = run(["--symbols", valid])
        assert result.returncode == 0
        assert "Scope 0 global" in result.stdout
        assert "signature=(integer, integer) -> integer" in result.stdout

        result = run(["--check", invalid, "--diagnostics=json"])
        assert result.returncode == 1
        assert '"severity":"error"' in result.stderr
        assert '"length":7' in result.stderr

        result = run(["--check", "all_features.bminor"])
        assert result.returncode == 0, result.stderr
    finally:
        for name in (valid, invalid, incomplete):
            path = os.path.join(ROOT, name)
            if os.path.exists(path):
                os.remove(path)

    print("All semantic and IntelliSense tests passed")


if __name__ == "__main__":
    main()
