# Week 10 - Day 4: SQL and Relational Database Questions

Angel De La Cruz


## Question 1 — SQL Injection (5 points)

What is SQL injection? Explain the difference between the SQL statement and its bound parameter values, and why parameterized queries protect against this vulnerability.

**Answer:**An SQL injection is an attack where the attacker inserts malicious SQL code inside the existing SQL code to manipulate the database. The SQL statement defines which operations will be executed by the database, and the bound parameters protects agains the SQL injections because the DB treats these values as data only, and not SQL code.

## Question 2 — Primary and Foreign Keys (5 points)

Explain the purpose of a primary key and a foreign key in a relational database. Give an example of how each could be used in a transaction-processing system.

**Answer:** A primary key identifies each unique record in a table, while a foreign key is used to make relationships between two tables and maintain integrity. E. g., a transaction ID might be the primary key for a Transactions table, and merchant ID could be the foreign key that references the Merchants table.

## Question 3 — Atomicity (5 points)

A transaction requires two related database updates, but the second one fails. Explain atomicity and how COMMIT and ROLLBACK preserve a consistent result.

**Answer:** Atomocity is that all operations inside a transaction must be completed succesfully, or none of them. A commit saves all the changes when the operation is successful. Also, Rollback undoes the changes in case there is any error.

## Question 4 — Lost Update (5 points)

Two database clients read the same record and both attempt to update it. What is a lost update? Explain one database-level method of preventing it.

**Answer:** A lost update is when two clients read the same value, so the second client overwrites the changes made by the first one. One way to prevent this migth be to use BEGIN IMMEDIATE before reading and updating the record, preventing other clients from writing to the DB until the first transaction finishes.

## Question 5 — Database Indexes (5 points)

A database contains millions of transaction records. Explain how an index can speed up searches by a transaction reference and date, and identify one cost of maintaining indexes.

**Answer:** An index helps the database to find specific records without having to search every row in a table. One cost of indexes is that they also use memory, so they could make operations slower.
