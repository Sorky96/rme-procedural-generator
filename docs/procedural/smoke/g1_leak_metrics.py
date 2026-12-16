"""Trend checks for the self-driven G1 dialog probe."""
from statistics import median

MIB = 1024 * 1024
SLOPE_LIMIT = 1.0  # MiB per cycle


def slope(values):
    n = len(values)
    mean_x, mean_y = (n - 1) / 2, sum(values) / n
    return sum((x - mean_x) * (y - mean_y) for x, y in enumerate(values)) / sum((x - mean_x) ** 2 for x in range(n))


def evaluate_trend(rows, warmup):
    """Rows include the pre-cycle baseline at index zero."""
    trend = {}
    tail = rows[warmup + 1:]
    for key in ('working_set', 'private_bytes'):
        trend[key + '_slope_mib_per_cycle'] = slope([int(r[key]) for r in tail]) / MIB
    reference = rows[warmup]
    for key in ('gdi_objects', 'user_objects', 'handles'):
        values = [int(r[key]) for r in tail]
        trend[key + '_slope_per_cycle'] = slope(values)
        trend[key + '_growth_after_warmup'] = values[-1] - int(reference[key])
        n = len(values)
        levels = [median(values[i * n // 3:(i + 1) * n // 3]) for i in range(3)]
        trend[key + '_medians'] = levels
        trend[key + '_sustained_growth'] = levels[0] < levels[1] < levels[2] and trend[key + '_slope_per_cycle'] > 0
    memory_ok = all(trend[key + '_slope_mib_per_cycle'] <= SLOPE_LIMIT for key in ('working_set', 'private_bytes'))
    resources_ok = not any(trend[key + '_sustained_growth'] for key in ('gdi_objects', 'user_objects', 'handles'))
    return trend, memory_ok and resources_ok
