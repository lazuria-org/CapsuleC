# Evaluating the C guidance

Give [the same exercise](transfer.md) to two independent authors with equal time and model.
Only the second sees the proposed guidance. Run the following on **trusted local C sources**.
This executes native programs. The timeout and sanitizers are diagnostics.

    python3 -B evals/compare.py control.c candidate.c

The grader checks transfer constraints, maximality and conservation on 4,096 boundary
tuples and 65,536 generated tuples under each compiler. A tie describes only these tests.
The first paired run on this exercise tied. Both solutions passed Clang and GCC.
The task, grader and skill fingerprints identify the comparison. Preserve original responses
and context separately if a reviewer needs them.

For design questions, give only the prompts from [the practice deck](decision-cases.json)
to each author. A separate reviewer scores anonymized responses, in the order of each task's
criteria, with a JSON object mapping each task ID to an array of booleans. Then run

    python3 -B evals/review.py control.json candidate.json

The score reports individual gains and losses. Incomplete scores are unresolved. Any loss
blocks promotion, even when the total improves. The published deck is practice material.
Use new hidden tasks for adoption, require at least one improvement, no lost criteria and a
human review. Keep the prior submission, rubric, compiler versions and command log with the
experiment. Neither evaluator edits skills. The consuming project owns specialized guidance.
