"""NH-NEXUS v1 gateway library. Does not modify SENTINEL firmware."""

from nh_nexus.protocol import (
    ADVERTISED_NAME,
    RX_UUID,
    SERVICE_UUID,
    TX_UUID,
)

__all__ = ["ADVERTISED_NAME", "RX_UUID", "SERVICE_UUID", "TX_UUID"]
