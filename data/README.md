# Data

- `get_curtois.py` downloads the 24 Curtois and Qu (2014) staff scheduling instances and the published solutions
  from [schedulingbenchmarks.org](https://www.schedulingbenchmarks.org/nrp/), checks their SHA-256 and unpacks them
  into `data/curtois/` (ignored by git). The site states no licence for redistribution, so the files are not
  committed. CI runs this script and caches the result.
- `best_known.csv` is the table of best known solutions and lower bounds from the same site, read on Dec 17 2026.
  Instances 1 to 23 are proven optimal (bound equals solution); Instance24 is within 1 of its bound.
