# Bugs found while building

## 1. Implied vol said "ok" for deep in-the-money options it could not solve
On a test grid of 1,896 European quotes, 277 came back failed or wrong, worst vol error 0.25.
They were deep in-the-money options whose time value was at rounding level (about 7e-15 on a
$50 price). Every volatility reprices them to the last digit, so Newton's first convergence
check passed and the solver returned its starting guess (0.30) with status Ok.

Fix: a quote whose time value is under 1e-9 of spot now returns `NoTimeValue` instead of a vol,
and the round-trip test only uses quotes with at least half a cent of time value (real quotes
move in cents). After: 1,332 of 1,332 solved, worst vol error 2e-10.

## 2. The Gamma-ringing test passed for the wrong reason
The first version priced a 1-week put on 400 nodes with 50 time steps. The time step was small
next to the space step, so plain Crank-Nicolson didn't ring and the "Rannacher fixes it" check
compared two good answers. Ringing needs large time steps relative to dx^2: the test now uses a
3-month put with 50 steps, where plain Crank-Nicolson's worst Gamma error is 122% of the true
peak Gamma and Rannacher start-up brings it to 0.02%.
