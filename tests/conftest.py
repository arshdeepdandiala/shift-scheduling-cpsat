from pathlib import Path

import pytest

from shiftsched.instance import read_instance

HERE = Path(__file__).parent


@pytest.fixture
def mini():
    return read_instance(HERE / "data" / "mini.txt")
