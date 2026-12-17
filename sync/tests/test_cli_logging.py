import logging
import re

import pytest

from remarkable_sync.cli import setup_logging


@pytest.fixture
def restore_package_logger():
    """setup_logging replaces the package logger's handlers, so put them back."""
    log = logging.getLogger("remarkable_sync")
    saved = (log.handlers, log.level, log.propagate)
    yield log
    log.handlers, log.level, log.propagate = saved


def test_log_lines_include_the_date(restore_package_logger):
    setup_logging(verbose=False)
    (handler,) = restore_package_logger.handlers
    record = logging.LogRecord(
        "remarkable_sync.sync.up", logging.INFO, __file__, 1, "pushed 3 documents", None, None
    )

    line = handler.format(record)

    assert re.match(r"^\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2} INFO pushed 3 documents$", line), line
